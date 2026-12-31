# EK-RA8P1のLAN更新とログ確認

EK-RA8P1 v1のCortex-M85向けのZephyrサンプルです。初回はオンボードJ-LinkにUSBで接続します。普段は基板のRJ45（J15）を使い、署名済みファームウェアを更新して、動作中のログをPCで確認します。

| 接続 | 用途 |
| --- | --- |
| 基板のDEBUG1（J10） | MCUbootと最初のアプリの書き込み |
| 基板のRJ45（J15） | DHCPでIPv4を取得し、UDP 1337でMCUmgrを受信 |
| ログ受信PCのUDP 5514 | 基板がsyslogを送信。受信PCのIPを初回ビルド時に設定 |

## 初回ビルドと書き込み

1. `prj.conf` の `CONFIG_LOG_BACKEND_NET_SERVER` を、ログ受信PCのLAN側IPv4アドレスに変更します。たとえば `192.168.1.20:5514` です。
2. Zephyr 4.5.1とZephyr SDK 1.0.1の `arm-zephyr-eabi` を用意します。[Zephyrの環境構築ガイド](https://docs.zephyrproject.org/latest/develop/getting_started/index.html)に沿って準備し、`west init -m https://github.com/zephyrproject-rtos/zephyr --mr v4.5.1` でZephyrを選択してから `west update` を実行します。仮想環境に `imgtool` もインストールしてください。
3. westワークスペースのルートで、書き込み用のイメージを生成します。秘密鍵は初回に作り、以後の更新でも同じ鍵を使います。

   ```sh
   app_dir="/path/to/ek-ra8p1-remote-connector"
   ota_key="$PWD/../ra8p1-update-key.pem"
   if [ ! -f "$ota_key" ]; then
     (umask 077 && imgtool keygen -t ecdsa-p256 -k "$ota_key")
   fi
   west build --sysbuild -b ek_ra8p1/r7ka8p1kflcac/cm85 \
     "$app_dir" -d build/ra8p1-lan -- \
     "-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"$ota_key\""
   ```

4. [SEGGER J-Link Software](https://www.segger.com/downloads/jlink/)を準備し、基板のDEBUG1（J10）をUSBで開発PCにつなぎます。次のコマンドでMCUbootとアプリを書き込みます。既存の出荷時デモはこの書き込みで置き換わります。

   ```sh
   west flash -d build/ra8p1-lan --runner jlink
   ```

5. 基板を給電してJ15をLANにつなぎます。J10を抜く場合は、電源アダプターを別のUSB給電口（たとえばJ11）に接続するか、マニュアルに沿って外部5 Vを供給します。USBシリアル初回確認時は115200 baudです。DHCPで割り当てられたIPは、ルーターのリース一覧かシリアルログで確認できます。1台で試す場合のZephyr既定MACは `74:90:50:01:02:03` です。

## ログを見る

ログ受信PCのこのリポジトリで次を実行します。Go 1.25以降を使います。5秒ごとにファームウェアのバージョンと確定状態が届きます。転送はリアルタイムで、受信開始前のログは対象外です。

```sh
go run ./cmd/ek-ra8p1-logs | tee ek-ra8p1.log
```

## LANから更新する

1. `VERSION` の `PATCHLEVEL` を `1` に上げ、同じ署名鍵で再ビルドします。更新から先は `west flash` の代わりに `mcumgr-client` を使います。
2. [mcumgr-client](https://github.com/vouch-opensource/mcumgr-client/releases)でファームを送信し、新版のハッシュを取得して試験起動します。`board_ip` は実際の基板IPに置き換えます。

   ```sh
   board_ip=192.168.1.42
   mcumgr-client --host "$board_ip" upload \
     build/ra8p1-lan/ek-ra8p1-remote-connector/zephyr/zephyr.signed.bin
   mcumgr-client --host "$board_ip" list
   ```

   `list` に表示された**新版**のハッシュを代入します。

   ```sh
   new_hash=ここに新版のハッシュ
   mcumgr-client --host "$board_ip" test "$new_hash"
   mcumgr-client --host "$board_ip" reset
   ```

3. 新版のログが届き、`list` で新イメージが `active` になったことを確認してから確定します。

   ```sh
   mcumgr-client --host "$board_ip" test "$new_hash" --confirm true
   mcumgr-client --host "$board_ip" list
   ```

   試験起動したサンプルは、`main()` 開始から約120秒で未確定なら再起動し、MCUbootが旧版に戻します。アプリが起動途中でハングした場合は、基板をリセットするか電源を入れ直すと、MCUbootによるロールバックが実行されます。MCUmgrのUDP通信に接続元認証はないため、更新用ポートは管理できるLAN内で使ってください。

## 参照資料

- [EK-RA8P1のZephyrボード資料](https://docs.zephyrproject.org/latest/boards/renesas/ek_ra8p1/doc/index.html)
- [基板の給電方法とEthernet端子](https://www.renesas.com/ja/document/mat/ek-ra8p1-v1-users-manual)
- [MCUmgrでの試験起動とイメージ確定](https://docs.zephyrproject.org/latest/samples/subsys/mgmt/mcumgr/smp_svr/README.html)
- [Zephyrネットワークsyslog](https://docs.zephyrproject.org/latest/samples/net/syslog_net/README.html)

## 開発とCI

Goの整形と `go vet` を確認し、単体・UDP結合テストのカバレッジをそれぞれ80%以上にします。ファームウェアはZephyrのツールでCortex-M85向けにビルドし、CI専用の使い捨て鍵で署名検証します。基板上での更新試験は実機で行います。

```sh
gofmt -l cmd internal
go vet ./...
for suite in Unit Integration; do
  go test -race -run "^Test$suite" -coverprofile "coverage-$suite.out" ./internal/...
  ./scripts/check-coverage.sh "coverage-$suite.out"
done
```

[コントリビューションガイド](../CONTRIBUTING.md) · [セキュリティ報告](../SECURITY.md) · [MITライセンス](../LICENSE)
