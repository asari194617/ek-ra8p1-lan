# EK-RA8P1 Remote Connector

EK-RA8P1のRJ45から基板へ直接接続し、PCから状態とログの確認、署名済みファームの送信、再起動を行うためのFreeRTOS用コネクターです。初回はオンボードJ-Linkから書き込みます。以降の操作は、基板のIPに到達できるPCから同じTCPポートを使います。

| 操作 | 接続先 |
| --- | --- |
| 状態確認 | `GET /v1/status` |
| 直近のログを取得 | `GET /v1/logs` |
| 署名済みファームを試験起動用にセット | `PUT /v1/firmware` |
| 遅延リセットを要求 | `POST /v1/reboot` |

基板がFreeRTOS+TCPでHTTPSを待ち受け、TLS 1.3でPCと基板の両方をML-DSA-65証明書で認証します。鍵共有は `SecP256r1MLKEM768`、暗号スイートは `TLS_AES_256_GCM_SHA384` に固定します。接続にはOpenSSL 3.5以降を使うcurlが利用できます。操作は表のHTTP APIで提供します。 [wolfSSLの耐量子TLS資料](https://www.wolfssl.com/documentation/manuals/wolfssl/appendix09.html)

- [FreeRTOSへの組み込み・鍵の準備・接続方法](docs/freertos.md)
- [Zephyr向けの従来のLANサンプル](docs/zephyr.md)

## 検証

CIはHTTPの単体テストと、OpenSSLのクライアントを使う耐量子TLS結合テストを実行します。HTTP実装の行カバレッジは両方で80%以上が必須です。Cortex-M85向けにコネクターとwolfSSLをコンパイルし、FreeRTOS+TCPの公開ヘッダーと照合します。

このリポジトリはFSPプロジェクトにリンクするコネクターを提供します。FSPのEthernet・RTC・乱数の初期化と、更新用のMCUbootアダプターは組み込み先に合わせて設定します。基板での書き込み、通信、更新は実機検証が必要です。

[コントリビューションガイド](CONTRIBUTING.md) · [セキュリティ報告](SECURITY.md) · [MITライセンス](LICENSE)
