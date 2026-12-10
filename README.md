# Float

**Windows 用の最軽量 PiP（ピクチャー・イン・ピクチャー）YouTube 再生専用ブラウザ。**
YouTube を、画面の隅に浮かぶ小さな窓で「ながら見」できます。
ビルド済みの exe は [Releases](https://github.com/nbvftyujnbnm/Float/releases) からダウンロードできます（zip を展開して起動するだけ）。

> Twitch・ニコニコ動画など、YouTube 以外のサイトもこの版で今まで通り開けます。
> メニューの「サイト」→「サイト一覧をホームにする」（`StartPage=sites`）で、スタートページを
> YouTube の軽いホームからサイト一覧に変えると、汎用版（1.x）と同じ使い方になります。
> 汎用版 1.x は [v1.0.0-beta.3](https://github.com/nbvftyujnbnm/Float/releases/tag/v1.0.0-beta.3) で保守を終え、この版に統合しました。

- **軽い**：exe 1 本（x64 で約 450 KB、VR 表示込み）。Windows 10/11 に標準で入っている WebView2（Edge のエンジン）を使うため、
  Chromium を同梱しません。インストール不要。
- **省メモリ**：WebView2 の補助プロセスをまとめ、フィット中は隠れたページ部分のメモリを手放し、
  広告・トラッカーの読み込みを止めます。再生中の合計メモリは、軽い動画で約 80 MB、
  ニコニコ動画で約 250 MB（対策なしでは 370 MB / 1.5 GB。[実測](docs/DESIGN.md#2-技術選定)）。
- **YouTube はプレイヤーだけで再生**：動画の URL を開くと、重い視聴ページの代わりに
  埋め込みプレイヤーだけのページで再生します（ページのメモリが約 3 分の 1）。埋め込みできない動画は自動で視聴ページを開きます。
  メニューの「YouTube の視聴ページで開く」で切り替えられます。
- **軽いホームと検索**：YouTube のホームや検索を開くと、Float の軽いページで一覧を表示します
  （検索結果・登録チャンネル・最近見た動画。広告と Shorts は並びません）。
  ページ下の「YouTube のページで開く」で YouTube 自身のページに切り替えられます。
- **VR に浮かべる（試作、x64）**：SteamVR を動かしているとき、メニューの「VR（SteamVR）に表示」で
  Float の窓を VR の中（目の前）に表示します。VRChat などのゲームと一緒に使えます。
- **PiP 特化**：常に最前面・枠なし・半透明・クリックスルー・画面の隅へワンキー移動。
- **動画フィット**：F11 で、どのサイトでも**動画だけを窓いっぱい**に表示。窓の形も動画の縦横比に合わせます。
- **再生専用**：ポップアップ・ダウンロード・通知などのブラウザ機能は持ちません。

仕様（満たすべき要件・性能予算・プルリクエストの検証）は [docs/SPEC.md](docs/SPEC.md)、
設計の詳細は [docs/DESIGN.md](docs/DESIGN.md)、今後の計画は [docs/ROADMAP.md](docs/ROADMAP.md) を参照してください。

## 使い方

`Float.exe` を起動すると、画面右下に小さな窓が開きます。スタートページ（既定は YouTube の軽いホーム、
設定でサイト一覧）で動画やサイトを選ぶか、URL や検索語を入力します。

```
Float.exe                                  前回のページ（初回はスタートページ）
Float.exe https://www.youtube.com/watch?v=…  URL を開く
Float.exe --fit https://www.twitch.tv/…     開いたら動画フィット
Float.exe lofi hip hop                     YouTube で検索
Float.exe --vr                             SteamVR のオーバーレイにも表示
```

リンクや動画ファイルを窓へドラッグ＆ドロップしても開けます。

### 操作

| 操作 | 機能 |
|---|---|
| **F11** / Ctrl+F | 動画フィット（動画だけを窓いっぱいに）／ Esc で解除 |
| **Alt + ドラッグ** | 窓を移動 |
| 枠をドラッグ／**Alt + ホイール** | サイズ変更（縦横比を維持） |
| 右クリック（動画の上では **Shift + 右クリック**） | メニュー |
| Ctrl+L | URL を開く／検索 |
| Ctrl+Shift+V | クリップボードの URL を開く |
| Ctrl+T | 最前面に固定／解除 |
| Ctrl+↑ / ↓ | 不透明度 |
| Ctrl+Alt+F | クリックスルー（窓越しに下のアプリを操作できる）の切替 |
| Ctrl+1 / 2 / 3 / 4 | 左上 / 右上 / 左下 / 右下へ移動 |
| Ctrl+M | ミュート |
| Alt+Enter | 全画面 |
| Alt+← / → 、F5 | 戻る / 進む、再読み込み |
| Ctrl+W | 閉じる（位置・サイズ・設定は保存されます） |

**動画フィット中**：Space/K 再生・停止、←→ 5 秒、J/L 10 秒、↑↓ 音量、M ミュート、0〜9 位置、< > 速度。
動画の上にマウスを置くとシークバーが出ます。サイト独自の UI（画質設定など）を使いたいときは、
フィットを解除するか、サイトの全画面ボタンを押してください（全画面がこの小窓の中に収まります）。

### VR（SteamVR）

SteamVR を起動してから、メニュー →「VR（SteamVR）に表示」を選ぶと、Float の窓が目の前 1.5 m に幅 80 cm で現れます
（PC の画面の Float の窓もそのまま残ります）。

- **VR の中で操作**：SteamVR のダッシュボード（メニューボタン）の下に「Float」のタブが出ます。そのタブ、
  またはダッシュボードを開いている間の目の前の Float を、コントローラーのレーザーで操作できます
  （指す＝マウス、トリガー＝クリック、スティック＝スクロール）。
- 「Float」タブの下の操作バー：**目の前へ**（目の前に置き直す）・**左手へ／右手へ／空間へ**（コントローラーの上に
  腕時計のように付ける。押すたびに 左手 → 右手 → 空間）・**小さく／大きく**・**戻る**・**検索**（SteamVR の
  キーボードで言葉か URL を入力）・**VR終了**。
- ページの入力欄（YouTube の検索欄など）をレーザーでクリックすると SteamVR のキーボードが開きます。確定すると欄に入り、
  1 行の欄ならそのまま送信（Enter）します。
- **つかんで移動**：ダッシュボードを開いている間（レーザーが出ている間）、空間に置いた窓の下に「つかんで移動」のつまみが出ます。
  つまみをレーザーで指してトリガーを引いたまま手を動かすと、窓が付いてきます。つかんだままスティックを前後に倒すと遠く／近くへ。
  離すとその場所で頭の方を向いて止まり、次の起動でもそこに出ます。つかまずにスティックを倒すと大きさが変わります。
- 「VR：目の前に移動」（操作バーの「目の前へ」）で、今向いている方向に置き直します（動かした場所は忘れます）。
- 不透明度（Ctrl+↑ / ↓）は VR の表示にも効きます。動画フィット（F11）にすると動画だけが映ります。
- 大きさは操作バーでも、`Float.ini` の `VrWidth`（cm、手では `VrHandWidth`）でも変えられます。距離は `VrDistance`（cm）、置き場所は `VrAttach`（0 空間・1 左手・2 右手）です。VR に表示したまま終了すると、
  次の起動でも VR に表示します（`VrOverlay=1`）。このとき SteamVR を勝手には起動せず、SteamVR を起動したところで現れます。
- SteamVR を閉じても Float はそのまま動き、VR をオンにしたままなら SteamVR を起動し直す（落ちたときも）と自動で VR に戻ります。
  待っている間はメニューに「（SteamVR の起動待ち）」と出ます。もう要らなければメニューで外してください。
- SteamVR（OpenVR）が必要です。Oculus ランタイムや Virtual Desktop（VDXR）だけで動かしているときは表示されません。
- Float の窓を最小化すると VR 側の表示も止まります。

### 設定

メニュー →「設定ファイルを開く」で `Float.ini` を編集できます（再起動後に反映）。
メニューの「サイト」に出す一覧や、検索先、枠の太さなどを変えられます。キーの一覧は
[docs/DESIGN.md](docs/DESIGN.md#49-設定ファイルfloatini) にあります。

**更新の確認**：起動するたびに 1 回だけ、GitHub に新しい版が出ていないか確認します。あれば画面の下に一度だけ
お知らせが出て、メニューの先頭の「新しいバージョン … をダウンロード...」からリリースのページを開けます
（ダウンロードはブラウザーで行います。Float が自動で更新することはありません）。
確認しないようにするには `Float.ini` で `UpdateCheck=0` にします。2.x には 2.x の、
汎用版（1.x）には 1.x の更新だけを知らせます。

exe と同じフォルダーに空の `Float.ini` を置くと**ポータブルモード**になり、設定とログイン情報を
そのフォルダーに保存します。

## 動作環境

- Windows 10 / 11（x64・ARM64）
- Microsoft Edge WebView2 ランタイム（Windows 11 と最新の Windows 10 には標準搭載。
  無い場合は起動時にダウンロードページを案内します）

## ビルド

CMake 3.20 以上。WebView2 SDK は CMake が自動で取得します。

**Visual Studio 2022 以降（推奨：exe 単体になります）**

```bat
cmake -S . -B build -A x64
cmake --build build --config MinSizeRel
rem -> build\MinSizeRel\Float.exe
```

ARM64 版は `-A ARM64`。

**MinGW-w64（Linux からのクロスビルドも可）**

```sh
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake
cmake --build build
# -> build/Float.exe と build/WebView2Loader.dll（同じフォルダーに置いて使います）
```

**テスト**

```sh
node tests/fit/run.js                       # 動画フィットのスクリプトを Chromium で検証（要 Playwright）
cmake -S . -B build-test -A x64 -DFLOAT_SELFTEST=ON && cmake --build build-test --config MinSizeRel
build-test\MinSizeRel\Float.exe --selftest out   # Windows 上で本体を自動操作して検証
```

GitHub Actions が push のたびに上記すべてを実行し、ビルド済みの exe を Artifacts に置きます。

**開発版（計測機能付き）**

Artifacts の `float-dev-x64` は、再生中のメモリを計測する機能を入れたビルドです。
展開して `bench.cmd` を実行すると、CI と同じ計測（ローカル動画・YouTube・ニコニコ動画）を
その PC で行い、`results\results.md` に結果の表を出します（約 10 分）。
GPU のある実機と CI（GPU なし）の比較に使います。`long.cmd` は 1 本の動画を再生し続け、
メモリが時間とともにどう増えるかを 10 秒ごとに記録します（`long.cmd 30 "URL"` で好きな動画を 30 分）。
詳しくは同梱の `README-dev.txt`。

## ライセンスについて

Float は [MIT ライセンス](LICENSE)です（zip に `LICENSE` として同梱）。自由に使用・改変・再配布できます。

配布物には Microsoft WebView2 SDK のローダーが含まれるため、同梱の `WebView2-LICENSE.txt` を一緒に配布してください。
x64 版は VR 表示に OpenVR SDK のヘッダーを使っているため、`OpenVR-LICENSE.txt`（BSD-3-Clause）も一緒に配布してください。
