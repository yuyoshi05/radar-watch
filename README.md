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

# Radar Watch

親指ほどの小型コンピュータと丸い画面で作った、腕時計型のデバイスです。
画面をタップするたびに、4つの画面が切り替わります。

| 画面 | できること |
|---|---|
| 待機 | 8〜12秒ごとにまばたきする顔が表示される |
| 時計 | 自分の手書き文字で時刻を表示する。長押しするとタイマーになる |
| カメラ | 長押しで写真を撮り、SDカードに保存する |
| レーダー | 鍵などに付けた紛失防止タグの電波を読み取り、近いほど赤い点が中心に寄る |

※レーダーは電波の強さから距離を推定しているだけで、点の角度は実際の方向を表していません。

現在は実機での動作確認と、3Dプリンターでのケースの設計を進めています。

---

## 開発者向けメモ

- 使用部品：Seeed Studio XIAO ESP32S3 Sense、Round Display for XIAO
- Arduino IDEで `radar_watch.ino` を開く
- Board: XIAO_ESP32S3 / OPI PSRAM / Huge APP
- Libraries: TFT_eSPI (Setup66_Seeed_XIAO_Round.h), I2C_BM8563
- `secrets_example.h` を `secrets.h` にコピーして設定する（Gitには登録しない）
- 詳しい仕様は `SPECIFICATION.md` を参照
- 未検証：実機でのコンパイル、タッチ、SD/カメラのピン競合、画面表示
