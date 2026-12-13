# 由比ヶ浜駅 天気・発車案内

Elecrow CrowPanel ESP32 5.79インチ白黒 E-paper（DIS08792E、横置き 792 × 272）用の Arduino スケッチです。

- 左側に鎌倉・由比ヶ浜周辺の今日の天気を大きな白黒アイコンで表示します。
- 中央に時間別予報を表示します。現在の時間帯から3行分の天気アイコンと天気名、気温、降水確率です。
- 右側に由比ヶ浜駅から鎌倉方面への発車時刻を表示します。現在の分を含む60分間が対象です。
- 時刻は起動後に Wi-Fi 経由で同期します。画面は毎分更新し、天気予報は15分ごとに取得します。取得に失敗した場合は毎分再試行し、該当時間の予報が残っていれば前回取得分と明示します。

## Arduino IDE で書き込む

1. ボードマネージャーに Espressif の `esp32` を追加します。コンパイル確認は 4.0.0 で行いました。追加ボードマネージャーの URL は [Espressif のインストールガイド](https://docs.espressif.com/projects/arduino-esp32/en/latest/installing.html) を参照してください。
2. ライブラリマネージャーで `GxEPD2`（1.6 以降）、`Adafruit GFX Library`、`U8g2_for_Adafruit_GFX`、`ArduinoJson`（7.x）を入れます。依存ライブラリのインストールを求められたら追加します。
3. `YuigahamaBoard/secrets.example.h` を同じフォルダ内の `secrets.h` にコピーし、2.4 GHz の Wi-Fi の SSID とパスワードを設定します。`secrets.h` は Git の対象外です。
4. `YuigahamaBoard/YuigahamaBoard.ino` を開き、USB データケーブルで接続した CrowPanel のポートを選びます。

   | Arduino IDE の項目 | 設定 |
   | --- | --- |
   | Board | ESP32S3 Dev Module |
   | Flash Size | 8MB (64Mb) |
   | PSRAM | OPI PSRAM |
   | USB CDC On Boot | Enabled |
   | Partition Scheme | Huge APP (3MB No OTA/1MB SPIFFS) |

5. 「書き込み」を実行します。シリアルモニターは 115200 baud です。画面の上下を逆に取り付ける場合は、スケッチ内の `panelRotation` を `0` から `2` に変えます。

## データ

- 本体は毎月1日午前5時（日本時間）に [江ノ島電鉄の由比ヶ浜駅公式時刻表](https://www.enoden.co.jp/train/station/yuigahama/time-table/) を確認します。電源や通信が使えなかった場合は、その月の次のオンライン時に確認し、取得・解析に失敗した場合は稼働中に1時間間隔で再試行します。
- 鎌倉方面の発車時刻が変わった場合は本体に保存して反映し、画面右下に「時刻表を更新しました」と10分間表示します。取得・解析に失敗した場合は、保存済みの時刻表（初回は `timetable.h` に収録した時刻表）で表示を続けます。公式ページの表の構造が変わった場合は、読み取り処理の更新が必要になることがあります。遅延・運休・臨時ダイヤは表示に反映されません。
- 予報は [Open-Meteo](https://open-meteo.com/en/docs) から HTTPS で取得します。初回の時刻同期と天気の取得にはインターネット接続が必要です。
- ボードの仕様は [Elecrow の 5.79 インチ版資料](https://www.elecrow.com/wiki/CrowPanel_ESP32_E-paper_5.79-inch_HMI_Display.html) を参照してください。
