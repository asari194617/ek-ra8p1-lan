#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
server=$1
openssl=${OPENSSL:-openssl}
curl=${CURL:-curl}
tmp=$(mktemp -d)
server_pid=
cleanup() {
    if [[ -n "$server_pid" ]]; then
        kill "$server_pid" 2>/dev/null || true
        wait "$server_pid" 2>/dev/null || true
    fi
    rm -rf "$tmp"
}
trap cleanup EXIT
cd "$tmp"
umask 077

root() {
    "$openssl" req -x509 -newkey ML-DSA-65 -noenc -days 1 -subj "/CN=$1" \
        -addext basicConstraints=critical,CA:TRUE,pathlen:0 \
        -addext keyUsage=critical,keyCertSign -out "$1.pem" -keyout "$1.key" 2>/dev/null
}

leaf() {
    local name=$1 authority=$2 usage=$3 algorithm=${4:-ML-DSA-65}
    "$openssl" req -new -newkey "$algorithm" -noenc -subj "/CN=$name" \
        -out "$name.csr" -keyout "$name.key" 2>/dev/null
    printf 'basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=%s\n' \
        "$usage" > ext
    if [[ "$usage" == serverAuth ]]; then printf 'subjectAltName=IP:127.0.0.1\n' >> ext; fi
    "$openssl" x509 -req -in "$name.csr" -CA "$authority.pem" -CAkey "$authority.key" \
        -CAcreateserial -days 1 -extfile ext -out "$name.pem" 2>/dev/null
}

root operator-ca
root board-ca
root foreign-ca
leaf board board-ca serverAuth
leaf operator operator-ca clientAuth
leaf stranger foreign-ca clientAuth
leaf wrong-role operator-ca serverAuth
leaf classical operator-ca clientAuth EC:<( "$openssl" ecparam -name prime256v1 )
"$openssl" x509 -in board.pem -outform DER -out board.der
"$openssl" pkey -in board.key -outform DER -out board-key.der
"$openssl" x509 -in operator-ca.pem -outform DER -out operator-ca.der

"$server" board.der board-key.der operator-ca.der 22 > listen &
server_pid=$!
for ((i = 0; i < 50; i++)); do
    [[ ! -s listen ]] || break
    kill -0 "$server_pid"
    sleep 0.1
done
read -r port < listen
[[ "$port" =~ ^[0-9]+$ ]]
url="https://127.0.0.1:$port"
common=(--disable --silent --show-error --max-time 8 --noproxy '*' --http1.1
        --tlsv1.3 --tls-max 1.3 --tls13-ciphers TLS_AES_256_GCM_SHA384 --cacert board-ca.pem)
profile=(--curves SecP256r1MLKEM768)
operator=(--cert operator.pem --key operator.key)

reject() {
    if "$curl" "${common[@]}" "$@" "$url/v1/status" >/dev/null 2>rejected; then
        printf 'A disallowed client reached the HTTP endpoint\n' >&2
        exit 1
    fi
}

reject "${profile[@]}"
reject "${profile[@]}" --cert stranger.pem --key stranger.key
reject "${profile[@]}" --cert classical.pem --key classical.key
reject "${profile[@]}" --cert wrong-role.pem --key wrong-role.key
reject "${operator[@]}" --curves prime256v1
reject "${profile[@]}" "${operator[@]}" --tlsv1.2 --tls-max 1.2

request() {
    "$curl" "${common[@]}" "${profile[@]}" "${operator[@]}" "$@"
}

[[ $(request --fail-with-body "$url/v1/status") == ready ]]
[[ $(request --fail-with-body "$url/v1/logs") == 'host test log' ]]
status() {
    request -o /dev/null -w '%{http_code}' "$@"
}
[[ $(status "$url/unknown") == 404 ]]
[[ $(status -X POST "$url/v1/confirm") == 503 ]]
[[ $(status -H 'Content-Length: 99999999999999999999999' "$url/v1/status") == 400 ]]
[[ $(status -H 'Content-Length: 1' "$url/v1/status") == 400 ]]
[[ $(status -H 'Transfer-Encoding: chunked' "$url/v1/status") == 400 ]]
[[ $(status -H 'Expect: unsupported' "$url/v1/status") == 417 ]]
[[ $(status -H "X-Large: $(printf '%03000d' 0)" "$url/v1/status") == 431 ]]
[[ $(status -X PUT "$url/v1/firmware") == 411 ]]
[[ $(status -X PUT -H 'Content-Length: 8193' "$url/v1/firmware") == 413 ]]
[[ $(request -o /dev/null -w '%{http_code}' -X POST "$url/v1/reboot") == 503 ]]
printf 'bad image' > bad-image
[[ $(request -o /dev/null -w '%{http_code}' -T bad-image "$url/v1/firmware") == 422 ]]
dd if=/dev/zero of=good-image bs=4096 count=1 2>/dev/null
[[ $(request -o /dev/null -w '%{http_code}' -H 'Expect: 100-continue' \
    -T good-image "$url/v1/firmware") == 202 ]]
[[ $(request -o /dev/null -w '%{http_code}' -X POST "$url/v1/reboot") == 202 ]]
[[ $(status -T good-image "$url/v1/firmware") == 409 ]]
wait "$server_pid"
server_pid=
