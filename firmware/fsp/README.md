# EK-RA8P1 v1向けFreeRTOS/FSPプロジェクト

Renesas FSP 6.7.0のSmart Configuratorで、`app/configuration.xml` と `bootloader/configuration.xml` からアプリとブートローダーを生成します。アプリはRMAC、基板のRGMII PHY、FreeRTOS+TCP、RTC、RSIP乱数を使います。Cortex-M85（CPU0）の単独構成で、基板のRJ45に接続します。基板設定は [RenesasのFreeRTOSネットワーク例](https://github.com/renesas/ra-fsp-examples/tree/2d5c5e7413db50baa569ab80865d8498c8ea71cb/example_projects/ek_ra8p1/Getting_started_with_FreeRTOS_Network) を元にしています。

## 準備とビルド

- [FSP 6.7.0](https://github.com/renesas/fsp/releases/tag/v6.7.0) を含むSmart Configurator、GNU Arm Embedded 14.3.Rel1、CMake、Ninja、`imgtool` を用意します。`RASC_EXE_PATH` に `rasc` 実行ファイルを指定し、GNU Arm Embeddedの `bin` を `PATH` に入れます。macOSの `rasc` はアプリバンドルの `Contents/MacOS` にあります。
- [コネクターの鍵作成手順](../../docs/freertos.md#証明書を準備する) で基板ごとに `board.der`、`board-key.der`、`operator-ca.der` を準備します。次にファーム署名鍵を生成し、公開部分の `firmware-pub.der` を同じディレクトリへ置きます。秘密鍵はソース管理の外に保存します。
- wolfSSL v5.9.6-stable（`e45c9bb894c69176b7c1b8c45aa04fbe258a3370`）のソースを別途用意します。

```sh
umask 077
keys=/path/to/private-board-provisioning
imgtool keygen -t ecdsa-p256 -k "$keys/firmware.pem"
imgtool getpub --encoding raw -k "$keys/firmware.pem" -o "$keys/firmware-pub.der"

export RASC_EXE_PATH=/path/to/rasc
bash firmware/fsp/build.sh build/ek-ra8p1-fsp "$keys" /path/to/wolfssl "$keys/firmware.pem" 1.0.0
```

生成物は `bootloader.hex`、`factory-app.hex`、`update.signed.bin` です。アプリの各生成物には基板固有のTLS秘密鍵が含まれるので、対応する基板へのプロビジョニングに使います。ビルド時と署名時に同じファーム署名鍵を使います。二回目以降も同じ公開鍵を維持し、バージョン番号を増やします。

## 初回書き込みと接続

1. オンボードJ-Link（J10）から `bootloader.hex` と `factory-app.hex` を書き込みます。プログラマで別々に書く場合は、先に書いた領域を消去しない設定を使います。既存ファームとMRAMの配置を確認してから開始してください。
2. 証明書検証に使うRTCをUSBでの初期設定時にUTCに合わせます。デバッガーから `ek_remote_board_time` で停止し、ブレークポイントを無効にしてから `call ek_fsp_set_utc(<現在のUTC Unix秒>)` を実行して再開できます。RTCが無効な間、HTTPSは待ち受けを開始しません。
3. RJ45からネットワークへ接続します。IPはDHCPで取得し、既定のフォールバックは `192.168.1.42/24` です。基板証明書のSANに合ったアドレスへ、[curlの接続例](../../docs/freertos.md#pcから操作する)を使って接続します。

## LANから更新する

1. 新バージョンの `update.signed.bin` を `PUT /v1/firmware` で送信します。アダプターはFSPのMRAMドライバーでセカンダリへ書き込み、全体の長さ、バージョン、MCUboot署名を確認してから試験起動を登録します。
2. `POST /v1/reboot` で再起動します。MCUbootがイメージを再検証し、スクラッチ領域を使ってスロットを交換します。
3. 再接続して `GET /v1/status` と `GET /v1/logs` で版を確認し、120秒以内に `POST /v1/confirm` を実行します。試験中に確定しない場合はタイマーで再起動して旧版へ戻ります。FreeRTOSスケジューラーが停止した場合は基板をリセットします。

| 領域 | MRAM範囲 | サイズ |
| --- | --- | --- |
| MCUboot | `0x02000000–0x0201FFFF` | 128 KiB |
| プライマリ | `0x02020000–0x02087FFF` | 416 KiB |
| セカンダリ | `0x02088000–0x020EFFFF` | 416 KiB |
| スクラッチ | `0x020F0000–0x020F7FFF` | 32 KiB |

プライマリのアプリ入口は512バイトのMCUbootヘッダーに続く `0x02020200` です。各スロット末尾の32 KiBは更新状態に使うので、LANアップロードの上限は384 KiBです。アダプターは試験起動や別の更新が保留中の場合に、新規アップロードを拒否します。

## 検証範囲

ローカルビルドはSmart Configuratorによる生成、Cortex-M85のELFリンク、テスト鍵による署名と検証を行います。実機でのEthernet、RTC保持、MRAMの交換と電源断後の復元はボード上で確認してください。

FSP設定にはRenesasのBSD-3-Clauseのサンプルを改変した部分が含まれます。元の通知は [NOTICE](NOTICE) に記載しています。
