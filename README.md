# Float

**Windows 用の最軽量 PiP（ピクチャー・イン・ピクチャー）動画サイト再生専用ブラウザ。**
YouTube・Twitch・ニコニコ動画などを、画面の隅に浮かぶ小さな窓で「ながら見」できます。
ビルド済みの exe は [Releases](https://github.com/nbvftyujnbnm/Float/releases) からダウンロードできます（汎用版は v1.x）。

> **汎用版（1.x）は v1.0.0-beta.3 で保守を終え、既定ブランチの 2.x に統合しました。**
> 2.x でメニューの「サイト」→「サイト一覧をホームにする」（`StartPage=sites`）にすると、この版と同じ使い方になります。
>
> これは**汎用版**（ブランチ `general-1.x`）です。YouTube 特化版（既定ブランチ）で入れた軽量化
> （プレイヤーだけのページ、軽いホームと検索、読み込み後と背面でのメモリ解放、広告の遮断、画質の上限）も入っています。
> 違いはスタートページ（汎用版は `[Sites]` のサイト一覧）だけです。

- **軽い**：exe 1 本（x64 で約 370 KB）。Windows 10/11 に標準で入っている WebView2（Edge のエンジン）を使うため、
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
- **PiP 特化**：常に最前面・枠なし・半透明・クリックスルー・画面の隅へワンキー移動。
- **動画フィット**：F11 で、どのサイトでも**動画だけを窓いっぱい**に表示。窓の形も動画の縦横比に合わせます。
- **再生専用**：ポップアップ・ダウンロード・通知などのブラウザ機能は持ちません。

仕様（満たすべき要件・性能予算・プルリクエストの検証）は [docs/SPEC.md](docs/SPEC.md)、
設計の詳細は [docs/DESIGN.md](docs/DESIGN.md)、今後の計画は [docs/ROADMAP.md](docs/ROADMAP.md) を参照してください。

## 使い方

`Float.exe` を起動すると、画面右下に小さな窓が開きます。スタートページでサイトを選ぶか、URL や検索語を入力します。

```
Float.exe                                  前回のページ（初回はスタートページ）
Float.exe https://www.youtube.com/watch?v=…  URL を開く
Float.exe --fit https://www.twitch.tv/…     開いたら動画フィット
Float.exe lofi hip hop                     YouTube で検索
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

### 設定

メニュー →「設定ファイルを開く」で `Float.ini` を編集できます（再起動後に反映）。
メニューの「サイト」に出す一覧や、検索先、枠の太さなどを変えられます。キーの一覧は
[docs/DESIGN.md](docs/DESIGN.md#48-設定ファイルfloatini) にあります。

**更新の確認**：起動するたびに 1 回だけ、GitHub に新しい版が出ていないか確認します。あれば画面の下に一度だけ
お知らせが出て、メニューの先頭の「新しいバージョン … をダウンロード...」からリリースのページを開けます
（ダウンロードはブラウザーで行います。Float が自動で更新することはありません）。
確認しないようにするには `Float.ini` で `UpdateCheck=0` にします。YouTube 版（2.x）には YouTube 版の、
汎用版（1.x）には汎用版の更新だけを知らせます。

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
