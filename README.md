# Radar Watch

XIAO ESP32S3 Sense + Round Display for XIAO. Arduino IDEで radar_watch.ino を開く。

- Board: XIAO_ESP32S3 / OPI PSRAM / Huge APP
- Libraries: TFT_eSPI (Setup66_Seeed_XIAO_Round.h), I2C_BM8563
- ESP32 Arduino core 2.x / 3.x のBLEコールバック差異に対応する分岐を追加（実ビルド未検証）。
- hand_digits.h は元のデータを同じフォルダへ追加。無い場合は標準フォント。
- secrets_example.h を secrets.h にコピーして設定（Gitに登録しない）。
- 待機→時計→カメラ→レーダー。時計長押しでタイマー。待機のまばたきは8〜12秒間隔、330ms。
- レーダーはRSSIによる概算距離のみ。角度は実方向ではない。Find Myの識別・MAC固定性は保証しない。
- 未検証: 実機コンパイル、タッチの通信仕様、SD/カメラのピン競合、RTCライブラリの型、画面表示。
