# EK-RA8P1でFreeRTOS Remote Connectorを使う

## 基板側に組み込む

1. e² studioとRenesas FSPで、EK-RA8P1のCortex-M85向けFreeRTOSプロジェクトを用意します。FSPのFreeRTOS+TCPとEthernetの設定を有効にし、RMAC、PHY、RGMII、IP設定は基板に合わせます。TCPと使うアドレスファミリーを有効にします。公式サンプルのEthernet設定を参照できます。 [RenesasのEK-RA8P1向けFreeRTOS+TCPサンプル](https://www.renesas.com/en/document/apn/ra-family-modbus-tcp-sample-program?r=25575951#page=56)
2. [firmware/freertos](../firmware/freertos) の `http.c`、`tls.c`、`freertos_transport.c`、`freertos_log.c` とヘッダーを追加します。wolfSSL v5.9.6-stable（`e45c9bb894c69176b7c1b8c45aa04fbe258a3370`）を別途用意します。wolfSSLとコネクターの両方に `WOLFSSL_USER_SETTINGS` を定義し、このディレクトリの `user_settings.h` をインクルードパスに加えます。ビルド確認に使用するFreeRTOS KernelはV11.3.4、FreeRTOS+TCPはV4.4.3です。 [wolfSSLの固定リリース](https://github.com/wolfSSL/wolfssl/releases/tag/v5.9.6-stable)
3. `ek_remote_board_seed` をFSPのRSIPハードウェア乱数に接続します。要求された全バイトを取得できた場合だけ `0` を返します。128ビットずつ出力するFSP APIを使う場合は、アラインメントを満たした一時バッファで生成し、必要なバイト数だけコピーします。`ek_remote_board_time` はRTCのUTCのUnix秒を返し、`output` が非NULLなら同じ値を書き込みます。時刻が未設定または利用不能なら `(time_t)-1` を返します。初回の書き込み時にRTCを設定し、電源再投入後の時刻保持も確認します。 [FSPのRSIP乱数](https://renesas.github.io/fsp/group___r_s_i_p___p_r_o_t_e_c_t_e_d.html)
4. 基板証明書、基板の秘密鍵、操作者用CA証明書をそれぞれDER形式で用意し、`ek_remote_credentials` に渡します。基板ごとに固有の鍵を使います。基板の秘密鍵はUSBでの初期プロビジョニングなどで格納し、ソース管理、共通の配布イメージ、CI成果物から除外します。
5. ネットワーク初期化後に専用FreeRTOSタスクから `ek_remote_freertos_run(8443, EK_REMOTE_IPV4, &credentials, &operations)` を一度実行します。IPv6用ビルドでは `EK_REMOTE_IPV6` を選べます。wolfSSLはこのタスクで使います。FreeRTOSのタスクスタックとCランタイムのヒープを確保し、証明書付きハンドシェイクと最大サイズの送信を実機で行って余裕を測定します。
6. アプリのログ出力を `ek_remote_log_append(data, length)` にも渡し、`operations.logs = ek_remote_log_snapshot` とします。この関数はアプリのタスクから呼べます。組み込みのリングバッファは最新の2048バイトを保持します。

同一LANでは基板のアドレスに直接接続できます。別ネットワークから接続する場合は、PCから到達可能な経路が必要です。既存ネットワークの経路で到達できるIPv6アドレスも使えます。別置きのVPNノードやサブネットルーターは不要です。

## 証明書を準備する

OpenSSL 3.5以降を使います。基板用と操作者用のCAを別々に作り、それぞれがML-DSA-65のリーフ証明書に直接署名します。操作者用CAで発行した `clientAuth` 証明書には、すべて同じ操作権限があります。証明書の更新とアクセス取り消しを運用に含めます。即時取り消しが必要な場合は、基板の操作者用CAを入れ替え、許可するクライアントに再発行します。 [OpenSSLのML-DSA設定](https://docs.openssl.org/3.5/man7/EVP_PKEY-ML-DSA/)

次は検証用一式を手元で作る例です。実運用ではCA秘密鍵をオフラインに置き、基板用・操作者用の秘密鍵を各端末で生成し、CSRだけをCAへ渡します。 `192.168.1.42` を固定IPに置き換えます。DNS名を用いる場合は `subjectAltName` に `DNS:基板名` を設定します。

```bash
umask 077
for role in board operator; do
  openssl req -x509 -newkey ML-DSA-65 -noenc -days 3650 \
    -subj "/CN=EK Remote $role CA" \
    -addext basicConstraints=critical,CA:TRUE,pathlen:0 \
    -addext keyUsage=critical,keyCertSign \
    -out "$role-ca.pem" -keyout "$role-ca.key"
  openssl req -new -newkey ML-DSA-65 -noenc -subj "/CN=EK Remote $role" \
    -out "$role.csr" -keyout "$role.key"
done
printf '%s\n' 'basicConstraints=critical,CA:FALSE' 'keyUsage=critical,digitalSignature' \
  'extendedKeyUsage=serverAuth' 'subjectAltName=IP:192.168.1.42' > board.ext
printf '%s\n' 'basicConstraints=critical,CA:FALSE' 'keyUsage=critical,digitalSignature' \
  'extendedKeyUsage=clientAuth' > operator.ext
for role in board operator; do
  openssl x509 -req -in "$role.csr" -CA "$role-ca.pem" -CAkey "$role-ca.key" \
    -CAcreateserial -days 90 -extfile "$role.ext" -out "$role.pem"
done
openssl x509 -in board.pem -outform DER -out board.der
openssl pkey -in board.key -outform DER -out board-key.der
openssl x509 -in operator-ca.pem -outform DER -out operator-ca.der
```

## PCから操作する

`board-ca.pem`、自分の `operator.pem` と `operator.key` をPCで使います。`curl --version` でOpenSSL 3.5以降にリンクされていることを確認します。URLのIPまたはホスト名は基板証明書のSANに合わせます。

```bash
board=https://192.168.1.42:8443
remote() {
  curl --disable --noproxy '*' --http1.1 --fail-with-body \
    --tlsv1.3 --tls-max 1.3 --curves SecP256r1MLKEM768 \
    --tls13-ciphers TLS_AES_256_GCM_SHA384 --cacert board-ca.pem \
    --cert operator.pem --key operator.key "$@"
}

remote "$board/v1/status"
remote "$board/v1/logs"
remote -H 'Expect: 100-continue' -T signed-image.bin "$board/v1/firmware"
remote -X POST "$board/v1/reboot"
```

## MCUbootとの接続

EK-RA8P1 v1から始める場合は、[FSPプロジェクトとMRAM更新アダプター](../firmware/fsp/README.md)が使えます。そこでの確定操作は `POST /v1/confirm` です。

`ek_remote_operations` の更新コールバックをFSPプロジェクトが使うMCUbootのパーティション設定に合わせて実装します。コールバックをすべて登録して容量を設定すると送信APIが有効になります。未設定の場合はHTTP 503を返します。

| コールバック | 実装側の処理 |
| --- | --- |
| `begin_image` | サイズと更新状態を確認し、非アクティブスロットを消去して準備。失敗時は自分で後処理 |
| `write_image` | データを順番に書き込み、フラッシュの書き込み単位に合わせて必要な分をバッファリング |
| `finish_image` | 書き込みを完了し、対象基板・対象コア・署名・許容バージョンを検証して試験起動を登録 |
| `abort_image` | 受信中断や検証失敗のときに不完全な候補を無効化し、次の更新を受け付ける状態に戻す |
| `schedule_reset` | HTTP応答を返せるよう、FreeRTOSタイマー等でリセットを遅延実行 |

`202 Accepted` は試験起動の登録またはリセットの予約が成功したことを示します。起動後の正常性確認とイメージ確定はアプリで行います。MCUbootにも起動時の署名検証と、選んだスロット方式でのロールバックを設定します。TLS用の認証鍵とファームの署名鍵は個別に管理します。 [RenesasのRA8 MCUbootガイド](https://www.renesas.com/en/document/apn/using-mcuboot-dual-core-ra8-mcus)

## ホスト検証とライセンス

```sh
cmake -S firmware/freertos -B build/freertos-host -DWOLFSSL_SOURCE_DIR=/path/to/wolfssl
cmake --build build/freertos-host
ctest --test-dir build/freertos-host --output-on-failure
```

ホスト試験はループバックでwolfSSLとOpenSSLを接続し、クライアント証明書なし、別CA、従来型公開鍵、従来型の鍵共有を拒否することを確認します。ホストの更新先はメモリ上のテスト用に置き換えます。実機のフラッシュ操作とリセットは組み込み先で検証します。

このリポジトリのコードはMITです。別途リンクするwolfSSLはGPLv3または商用ライセンスで提供されています。リンク済みファームウェアを配布する場合は、wolfSSLのライセンス条件が適用されます。 [wolfSSLのライセンス](https://www.wolfssl.com/license/)
