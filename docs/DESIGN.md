# Float 設計書 — Windows 用・最軽量 PiP 動画サイト再生専用ブラウザ

満たすべき要件と性能予算は [SPEC.md](SPEC.md)。この文書は、それをどう実現しているか（設計と理由）を書く。

## 1. 目的と要件

動画サイト（YouTube / Twitch / ニコニコ動画 など）を、**画面の隅に浮かぶ小さな窓**で
「ながら見」するためのブラウザ。汎用ブラウザの機能は削り、PiP 再生だけに特化する。

| 区分 | 要件 |
|---|---|
| 軽さ | 配布物が小さい／追加ランタイムが要らない／ホスト側の常駐メモリと待機 CPU が最小 |
| PiP | 常に最前面・枠なし・ドラッグ移動・サイズ変更・縦横比維持・半透明・クリックスルー・画面の隅へ移動 |
| 動画特化 | どのサイトでも「動画だけを窓いっぱい」にできる。サイトごとの個別対応に頼らない |
| 再生専用 | ポップアップ・ダウンロード・通知・パスワード保存などのブラウザ機能は持たない |
| 対応 OS | Windows 10 / 11（x64・ARM64） |

## 2. 技術選定

| 方式 | 配布サイズ | 追加ランタイム | 評価 |
|---|---|---|---|
| Electron | 100 MB〜（Chromium 同梱） | 不要 | ✗ 重い |
| CEF | 100 MB〜（Chromium 同梱） | 不要 | ✗ 重い |
| Tauri（Rust + WebView2） | 数 MB | 不要 | △ 軽いがフレームワーク層が乗る |
| WinForms / WPF + WebView2 | 数百 KB + DLL 群 | .NET | △ |
| **C++ / Win32 + WebView2（採用）** | **exe 1 本・数百 KB** | **不要** | ◎ |

**採用理由**

- **WebView2 ランタイムは Windows 10/11 に標準搭載**（Evergreen 版。Edge と同じエンジンで自動更新）。
  Chromium を同梱しないので配布物は exe だけになる。H.264/AAC、ハードウェアデコード、
  最新の Web 標準がそのまま使える。
- ホスト側は **Win32 API と COM を直接呼ぶ C++** だけ。フレームワーク・GUI ツールキット・
  .NET・VC++ 再頒布パッケージのどれにも依存しない（CRT は静的リンク）。
- 動画のデコードと描画は WebView2（= Edge）側で行われるため、
  ホストを軽くしても再生性能は Edge と同等。

> 正直な注記：メモリの大半は WebView2 のプロセス（ブラウザ本体・ページ描画）が使い、
> 特に重いのは**サイト自身のスクリプト・広告・画像**。Float はプロセス構成と、
> フィット中に使われないページ部分のメモリを減らす（4.4）。
>
> 旧ビルドの実測（GitHub Actions の Windows Server 2025、4 CPU / 16 GB、GPU なし、WebView2 158。
> `tests/memory/run.ps1`、フィット後 10 秒から 30 秒間の中央値）：
>
> | 再生中 | 対策なし：合計 WS / 専有 WS / プロセス | Float 既定：合計 WS / 専有 WS / プロセス |
> |---|---|---|
> | ローカル 720p VP9 動画（下限） | 373 / 94 MB / 8 | **79 / 37 MB / 5** |
> | ニコニコ動画 sm9 | 1,523 / 677 MB / 14 | **246 / 156 MB / 6** |
> | YouTube（CI では動画が配信されないためページのみ） | 556 / 250 MB / 8 | **131 / 67 MB / 5** |
>
> 合計 WS は全プロセスのワーキングセットの合計（共有 DLL は重複して数える）、
> 専有 WS はタスクマネージャーの「メモリ」列と同じ数え方。確保量（コミット）は
> フィット中の解放では変わらず、使われていないページが OS に返されるだけなので、
> 動きの多いサイトでは再生中に一部が戻る（ニコニコ動画で 89 → 254 MB）。
> 比較対象は Float の省メモリ設定を切り替えた試行。Edge 標準 PiP との比較には Windows 実機での同条件の測定が必要。
>
> exe サイズ（MSVC、MinSizeRel）：x64 約 390 KB、ARM64 約 370 KB（VR・更新の確認を含む）。サイズは目安で、軽さは実行中のメモリと CPU で判断する。

## 3. 全体構成

```
Float.exe（ホスト。単一スレッド STA、メッセージループのみ）
 ├─ main.cpp     起動・引数・メッセージループ
 ├─ window.cpp   枠なし窓、ヒットテスト、縦横比、不透明度、クリックスルー、
 │               全画面、メニュー、ショートカット、URL バー
 ├─ browser.cpp  WebView2 の生成・設定・イベント処理
 ├─ config.cpp   Float.ini（UTF-16）の読み書き
 ├─ util.cpp     入力 → URL / 検索 URL 変換 など
 ├─ vr.cpp       VR 表示：窓のキャプチャ（D3D11 テクスチャ）→ SteamVR のオーバーレイ（x64）
 │               置き場所の計算は vr_pose.h
 ├─ update.cpp   起動時の更新の確認（GitHub のリリース。判定は update_rules.h）
 └─ リソース     float.js（全ページ・全 iframe に注入） / home.html（スタートページ）
                 / アイコン / マニフェスト（Per-Monitor V2 DPI）
        │ COM
        ▼
Microsoft Edge WebView2 Runtime（OS 同梱・共有）
        ▲  chrome.webview.postMessage("drag" | "grow" | "menu" | "ID:fit:1" | "ID:aspect:W:H" | "edit:1:…")
        │  ExecuteScript("__float.fit(true, wait, ID)")
float.js（各ページ・各 iframe。待機中はイベントリスナー数個だけ）
```

WebView2 のイベントハンドラー内では入れ子のメッセージループ（メニュー、ダイアログ、
ウィンドウ移動）を回さず、`PostMessage` でウィンドウプロシージャへ戻してから実行する。

## 4. 詳細設計

### 4.1 ウィンドウ（PiP の器）

| 機能 | 実装 |
|---|---|
| 枠なし | `WS_POPUP \| WS_THICKFRAME` + `WM_NCCALCSIZE` で 0 を返し、クライアント領域＝ウィンドウ全体にする |
| サイズ変更 | 周囲 4 px（DPI 倍率）だけ WebView を避けて残し、`WM_NCHITTEST` で `HTLEFT` などを返す。OS 標準のリサイズとカーソルがそのまま使える |
| 移動 | **Alt + ドラッグ**。float.js が検出 → ホストが `ReleaseCapture` + `WM_NCLBUTTONDOWN(HTCAPTION)` |
| 拡大縮小 | **Alt + ホイール**（±10%）。画面の隅に近い角を固定し、作業領域内に収める |
| 縦横比 | `WM_SIZING` で動画領域の比率を保つ。フィット中は実際の動画解像度（`videoWidth/Height`）に追従 |
| 最前面 | `HWND_TOPMOST`（既定オン） |
| 不透明度 | `WS_EX_LAYERED` + `SetLayeredWindowAttributes`。**100% のときは Layered を外す**（合成コストを払わない） |
| クリックスルー | `WS_EX_LAYERED \| WS_EX_TRANSPARENT`。解除用のグローバルホットキー Ctrl+Alt+F は**有効中だけ**登録。タスクバーのシステムメニューからも解除できる |
| 画面の隅へ | Ctrl+1〜4 で作業領域の四隅へ |
| 全画面 | Alt+Enter でモニター全体（角丸・枠を一時解除） |
| 最小化 | WebView を非表示にし、メモリ使用目標を LOW に（音声は継続） |
| DPI | Per-Monitor V2。`WM_DPICHANGED` で再配置 |
| Windows 11 | 小さい角丸、ダークのシステム UI |

### 4.2 動画フィット（このアプリの核）

サイトごとの個別対応（YouTube の embed URL への変換など）は行わず、**どのサイトでも動く汎用処理**にした。

1. **対象の選択**：ページ内の `<video>`（開いた Shadow DOM 内も含む）を
   「面積 × 再生中 × 読み込み済み × ミュートでない」でスコア化し、最大のものを選ぶ。
   無ければ最大の `<iframe>` を選び、その中の float.js に処理を委ねる（**クロスオリジンでも可**）。
2. **DOM は一切動かさない**：対象に属性を付け、Constructable Stylesheet
   （`adoptedStyleSheets`）で以下を適用する。
   - 対象：`position: fixed` で全面、`object-fit: contain`、最前面
   - それ以外：`visibility: hidden`（クリックも素通りする）
   - 祖先：`transform` / `filter` / `contain` / `opacity` など、`position: fixed` を閉じ込める
     プロパティを無効化（Shadow DOM の境界もまたぐ）
3. **CSP に阻まれない**：`<style>` 要素を挿入しないので、`style-src` を制限したサイトでも効く。
4. **サイトのプレイヤーは動いたまま**：広告・字幕・画質切替・自動再生はサイト側の処理のまま。
   隠れたサイト UI の代わりに、ネイティブの `controls`（シークバー・音量）、
   キー操作（Space/K、←→、J/L、↑↓、M、0〜9、< >）、OSD 表示を提供する。
5. **追従**：1 秒ごとに対象が生きているか確認し、プレイヤーが差し替わったら（SPA 遷移など）選び直す。
   ページを移動してもフィットは維持し、新しいページで動画が現れるまで最大 10 秒待つ。
6. **縦横比の連動**：動画の解像度をホストへ通知し、窓の形を動画に合わせる（4:3 なら 4:3 に）。

もう一つの方法として、**サイトの全画面ボタン**も使える。`ContainsFullScreenElementChanged` を
既定では無視するので、サイトの全画面表示がこの小窓の中いっぱいになる
（＝サイト自身のコントロール付きの PiP）。設定でモニター全画面に切り替えられる。

### 4.3 「再生専用」にするための制限

| 項目 | 挙動 |
|---|---|
| ポップアップ | ユーザー操作によるものだけ同じ窓で開く。広告などの自動ポップアップは破棄 |
| ダウンロード | すべてキャンセル |
| 権限 | 自動再生のみ許可。カメラ・マイク・位置情報・通知・クリップボード読み取りなどは拒否 |
| フォーム | パスワード保存・自動入力オフ |
| 誤操作 | タッチパッドのスワイプによる戻る／進むをオフ |
| 右クリック | ブラウザのメニューを Float のメニューに置換（テキスト入力欄と選択中は標準のまま） |
| 配色 | ページには `prefers-color-scheme: dark` を通知（YouTube などがダークテーマになる） |

### 4.4 軽量化の工夫

| 対象 | 工夫 |
|---|---|
| 実行ファイル | C++/Win32 のみ。CRT 静的リンク、`/O1 /GL /OPT:REF /OPT:ICF`。MSVC 版はローダーも静的リンクして **exe 1 本** |
| ランタイム | OS 同梱の WebView2 を共有するので追加ダウンロードなし |
| 待機中 | タイマーもポーリングもない（フィット中の 1 秒ごとの確認のみ）。ページへの注入スクリプトもイベントを待つだけ |
| ブラウザ引数 | `--disable-features=msWebOOUI,msPdfOOUI`（Edge 独自 UI を停止し、SmartScreen は WebView2 の既定を使用） |
| プロセス統合（`MemorySaver`） | ネットワーク・音声の処理を WebView2 のブラウザプロセス内で動かす（`NetworkServiceInProcess2`、`AudioServiceOutOfProcess` 無効）。プロセスは 8 → 6 個。GPU プロセスは分けたまま：`--in-process-gpu` では D3D11 の動画デコーダーがブラウザプロセスに入り、フィット中の解放（TrimInFit）と組み合わさると実機で再生が止まった（ニコニコ動画、DECODER_UNDERFLOW）。分けておく費用は実機で約 10 MB。戻る／進むキャッシュと予備レンダラーも止め、JavaScript エンジンを省メモリ設定（`--js-flags=--optimize-for-size`、ニコニコ動画で確保量 −40 MB）にする。ページを描くレンダラーのサンドボックスはそのまま |
| フィット中の解放（`TrimInFit`） | 動画だけを表示して 5 秒たったら WebView2 のメモリ目標を LOW にし、隠れているページ部分のメモリを手放させる。フィット解除・ページ移動・最小化からの復帰で NORMAL に戻す |
| 読み込み後の解放（`TrimAfterLoad`） | 読み込み中に触ったメモリを、各プロセスは使い終わっても抱えている（YouTube の検索結果で合計 650 MB 前後）。読み込み（YouTube 内の画面遷移を含む）から 10 秒後に、Float と WebView2 のプロセスのワーキングセットを解放する。使い続けている部分はすぐに戻る（スタンバイリストからのソフトフォールト） |
| 背面での解放（`TrimInBackground`） | PiP では、ほとんどの時間ユーザーは別の窓で作業し、Float はアクティブでない。別の窓が 15 秒以上アクティブなら、フィットしていない閲覧ページでもメモリ目標を LOW にして補助プロセスを解放する。Float をクリックすれば NORMAL に戻る。VR の中で操作している間（レーザー・トリガー・キーボード・タブ）もアクティブと同じに扱う（#13 P1）：FloatVR の画面の外の窓はアクティブにならないので、これがないと VR で使っている間もずっと LOW になり、解放したページを読み戻し続ける。見ているだけ（PiP で横目に見ているのと同じ）は LOW のまま |
| 2 窓の解放の調停（#13 P1） | 動画の窓と Discord の窓はブラウザーのプロセスを共有する（4.6）。解放は元は「自分の子の WebView2 プロセス全部」で、先に起動した窓（ブラウザーの親）が LOW になると、もう一方が使っている GPU プロセスやレンダラーまで解放していた（読み戻しで動画が引っかかりうる）。いまは F-V12 の数え方（`FloatProcessSet`：GetProcessInfos・もう一方のホスト・子のプロセス、作られた時刻で PID の使い回しを除く）で対象を集め、もう一方の窓（同じ exe）が LOW でない間は自分のホストだけにする。LOW かどうかは窓のプロパティ（`FloatMemoryLow`）で伝える（プロセスをまたいで読め、窓と一緒に消える）。自分のレンダラーは LOW のメモリ目標で WebView2 が解放する |
| フィット中の描画（`ThrottleInFit`） | 動画以外は隠れているのに、サイトの `requestAnimationFrame` ループ（コメント層、プレイヤー UI、広告）は毎フレーム描き続ける。フィットした文書ではそのコールバックを 1 秒に 1 回まとめて実行する。動画の再生はこれを使わず、プレイヤーはフレームが来ないバックグラウンドタブでも動くよう作られているので、再生は止まらない |
| 動画形式（`HardwareDecodeOnly`） | GPU がデコードできない VP9 / AV1 はページに「非対応」と答え、サイトに H.264 を選ばせる（CPU デコードを避ける）。GPU が対応していればそのまま使う |
| 画質の上限（`MaxVideoHeight`、既定 720） | `isTypeSupported` / `canPlayType` / `decodingInfo` の問い合わせのうち、上限より高い解像度を含むものに「非対応」と答え、サイトの自動画質を上限以下に留める。YouTube（視聴ページと埋め込み）では、それでも高い画質が流れたとき（`video` の `resize`）にプレイヤーの `setPlaybackQualityRange` で上限以下の最高画質に固定する |
| 先読み上限（`BufferAhead`、既定 30 秒） | 同じ文書で動画への対応を確認できた MSE バッファに限り、設定秒数より先までバッファ済みの追加時に `QuotaExceededError` を返す。再試行時の挙動はプレイヤーに依存する |
| 再生済みの保持（`MediaBufferMB`、既定 64 MB） | Chromium は MSE バッファの再生済みの部分を、プレイヤーが消さない限りバッファ 1 本が映像 150 MB（音声 12 MB）に達するまで持ち続ける。消さないプレイヤーでは、再生を続けるほど最初の十数分はメモリが増えていく（1.5 Mbps の動画で 1 分に約 13 MB、CI の 12 分で +140 MB）。Chromium の `--mse-video-buffer-size-limit-mb` / `--mse-audio-buffer-size-limit-mb` で上限を 64 MB / 8 MB に下げ、超えたら再生済みの部分から捨てさせる。先読み（`BufferAhead` の 30 秒は 720p で 10 MB 前後）には十分な余裕を残す |
| YouTube の軽量ページ（`YouTubeHome`） | YouTube のホーム・検索結果・チャンネル（`/`、`/results`、`/feed/subscriptions`、`/@…` などとその動画・ライブ・再生リストのタブ）への遷移は、exe 内の `ythome.html` を `https://www.youtube.com/_float/home` として返す（`_` で始まるパスは YouTube のチャンネル URL にならない）。YouTube のオリジン上なので、ページは YouTube 自身のアプリと同じ API（`youtubei/v1/search`・`browse`）をログイン状態のまま呼べる（`SAPISID` から `SAPISIDHASH` を作る）。応答は木全体をたどって `videoRenderer` / `lockupViewModel` / `playlistRenderer` だけを拾い、広告と Shorts の要素は読まない（YouTube が描画形式を変えても壊れにくい）。サムネイルは `i.ytimg.com` の 320×180 を遅延読み込み。続きはボタンで読む（自動では読まない）。チャンネルは `navigation/resolve_url` で ID に直し、`browse` の答えにあるタブ（動画・ライブ・再生リストだけ）の `params` で一覧を読む。YouTube のアプリ（JS 数 MB、DOM 数千要素）を読み込まないのが軽さの元。**YouTube の Service Worker は使わない**：YouTube 自身のページを開いたことのあるプロファイル（汎用版 1.x、`float=off`、以前の版）では、YouTube の Service Worker が `/_float/home` への遷移に自分で答え、Float のページの代わりに YouTube の 404 が出た（Float は Service Worker からの要求も差し替えるが、遷移そのものは届かなかった）。起動時、最初の遷移の前に DevTools プロトコルの `Storage.clearDataForOrigin`（`service_workers,cache_storage`、Cookie は消さない）で消し、www.youtube.com の文書では `ServiceWorkerContainer.register` を拒む（文書の作成時に注入）。通知もオフラインも Float には不要で、YouTube のページごとにワーカーを起こさない分だけ軽い。保険として、軽量ページが 404 で終わったらキャッシュを使わない再読み込み（Service Worker を通らない）を 1 回だけ行う |
| YouTube のプレイヤーページ（`YouTubePlayer`） | YouTube の動画 URL は、視聴ページ（DOM 約 4,700 要素・JS ヒープ約 95 MB）ではなく、exe 内の `player.html` を `https://float.example/watch` として返し、その中の埋め込みプレイヤーで再生する（`WebResourceRequested` で応答し、外部には通信しない。https のページなので埋め込みに必要な参照元が付く。YouTube 自身のオリジン上に置くと、埋め込みはエラー 152 で再生を拒んだ）。CI のページだけの計測で合計 WS 211 → 80 MB、専有 138 → 32 MB。遷移は読み込み前に差し替え（`NavigationStarting`）、YouTube 内の画面遷移（`SourceChanged` で新しい文書でないもの）は `location.replace` で履歴ごと置き換える。埋め込み禁止（IFrame API の `onError` 101/150/152/153）は視聴ページへ切り替える |
| 起動時 | 既定背景を黒にして白いフラッシュを防ぐ |
| 描画 | 不透明度 100% では Layered ウィンドウにしない。最小化中は WebView を非表示にしてメモリ目標 LOW |
| 機能 | ダウンロード、通知、パスワード管理、ステータスバーなど再生に不要なものを無効化 |

### 4.5 VR 表示（SteamVR オーバーレイ）

PCVR（特に VRChat）の中で Float を見るための表示先。Float の窓をそのまま VR に映すので、
フィット・プレイヤーページ・メモリの対策は VR でもそのまま効く。

| 部分 | 内容 |
|---|---|
| キャプチャ | Windows.Graphics.Capture で Float の窓を取る。`CreateFreeThreaded` のフレームプールの `FrameArrived`（プールのスレッドで呼ばれる）で窓へメッセージ（`WM_APP_VRFRAME`）を 1 つだけ送り、UI スレッドがそれを受けて届いた最新のコマだけを自前の D3D11 テクスチャへ GPU 上でコピーする（CPU へのコピーなし）。メッセージが処理されるまでは次のコマが来ても送らない（溜まらない）。`FrameArrived` のハンドラー（`TypedEventHandler<Direct3D11CaptureFramePool, IInspectable>`）は C++/WinRT なしで手で書き、その IID は WinRT の決まり（pinterface の署名から UUID v5）で求めた値を埋め込む。登録できない環境では従来どおりタイマーで覗く。カーソルと黄色い枠は出さない。WinRT の型は C++/WinRT を使わずに ABI のインターフェースを手で宣言し（MSVC と MinGW の両方で同じコード）、`d3d11.dll`・`dxgi.dll`・`combase.dll` の関数は VR を始めたときに `GetProcAddress` で取る（VR を使わなければ読み込まない） |
| GPU | テクスチャは SteamVR が使う GPU（`IVRSystem::GetDXGIOutputInfo`）の上に作る。ノート PC など GPU が 2 つあるときに GPU 間のコピーを避ける |
| SteamVR | `openvr_api.dll` を同梱せず、SteamVR 自身の `vrclient_x64.dll` を、`openvr_api.dll` と同じ手順（`%LOCALAPPDATA%\openvr\openvrpaths.vrpath` の `runtime` → `VRClientCoreFactory`）で読み込む。ビルドに使うのは OpenVR SDK のヘッダー `openvr.h` だけ（CMake が SHA-256 検証付きで取得、BSD-3-Clause） |
| オーバーレイ | アプリ種別 `VRApplication_Overlay`（ゲームと並んで動き、SteamVR のアプリ一覧を奪わない）。ワールド固定のオーバーレイを、頭の位置から `VrDistance` cm 先、頭の左右の向きだけに合わせて置く（首をかしげていても水平）。幅は `VrWidth` cm、高さはテクスチャの縦横比、不透明度は窓の不透明度（20% 以上）。`SetOverlayTextureBounds` で URL バーと枠を除いた部分だけを見せる。手に付けるとき（`VrAttach`）は `SetOverlayTransformTrackedDeviceRelative` でそのコントローラーに付ける：コントローラーの 8 cm 上・5 cm 手首寄りに、X 軸まわりに 50° 起こして顔へ向ける（腕時計を見る姿勢）。コントローラーがつながる／役割が変わる（`VREvent_TrackedDeviceActivated` / `RoleChanged`）たびに付け直し、外れたら（`Deactivated`）戻るまで目の前に置く |
| 手首を見ると出る | 手に付けた窓は、ふだんは `HideOverlay` で隠し、腕時計を見るように手首を顔へ向けて見たときだけ `ShowOverlay` する（`VrGlance`）。毎フレーム、ヘッドセットとその手のコントローラーの姿勢から、窓の表（+Z）と窓→頭の向きの角度、視線（頭の -Z）と頭→窓の角度、距離を見る（`vr_pose.h` の `WristLook`）。出す条件（45°・30°・80 cm）と隠さない条件（65°・50°・1 m）を分けて、境目でちらつかないようにし、出し入れはレーザーと同じ `Aim`（150 ms 続いたら出す、外れて 400 ms で隠す）。レーザー・トリガー・キーボードを使っている間は隠さない。ダッシュボードを開いている間はいつも出す。隠している間はテクスチャを送らず（V-4 と同じ扱い）、レーザーも操作バーも出さないので、手を下ろしている間の負荷は姿勢を 1 回読むだけ。ボタン操作（ダブルタップなど）は使わない：SteamVR Input の設定ファイルが要り、ゲームと同じボタンを取り合うため |
| つかんで移動と操作バー | 3 つ目のオーバーレイ（操作バー、1024×64 を GDI で描いて `SetOverlayRaw`、見た目が変わるときだけ）を窓の下に置く。左の 384 px がつかむ所、右の 5 つがボタン（目の前へ・手・戻る・検索・メニュー、タブの操作バーと同じ `UseTool`。トリガーを離したときに働く）。メニュー（#9）は新しいオーバーレイを作らず、このバーの絵を下へ 64 px ずつ伸ばして 4 つずつ項目を並べる（絵・マウスの縮尺・窓の下の位置・ゲームの中の当たり判定がその高さに従う）。タブの操作バーは、項目を 6 つずつ並べたものに切り替える。項目は PC のメニューと同じコマンドを窓へ送る。手に付けている間も出し（手からのずれ × 窓の下）、つかむと手から外して空間へ（手での幅のまま `VrWidth` に）。今の SDK には `SetOverlayTransformOverlayRelative` がないので、窓の置き場所（立った姿勢の空間の 3×4 行列）を Float が持ち、バーはそこからのずれで置く。ダッシュボードの開閉（`VREvent_DashboardActivated` / `Deactivated`）と、ゲームの中ではレーザーの出し入れ（次の行）で出し入れする。つかむ所でトリガー（`VREvent_MouseButtonDown`）を受けたら、レーザーを持つコントローラー（`GetPrimaryDashboardDevice`、分からなければイベントの機器、ゲームの中では指しているコントローラー）の今の姿勢 C から、窓をそのコントローラーの座標で表した C⁻¹·窓 を求め、窓とバーを `SetOverlayTransformTrackedDeviceRelative` でそのコントローラーに付ける（SteamVR が動かすので遅れも Float の負荷もない。レーザーも窓と一緒に動くので、バーから外れない）。離したら（`MouseButtonUp`・`MouseLeave`・ダッシュボードを閉じた）そのときの C·(C⁻¹·窓) の位置で、頭の方を向き X 軸を水平にした向きに直して空間に置き、`VrPlace` に 12 個の数で残す。つかんだままのスティックは、レーザーが当たっている点を中心にコントローラーからの距離を 1.15 倍ずつ変える（当たっている点がレーザーの上に残る）。行列の計算（掛け算・逆・頭の方を向ける・ini の読み書き）は OpenVR に依らない `src/vr_pose.h` にまとめ、`tests/vr/test.cpp` が Linux で確かめる |
| ゲームの中での操作 | ダッシュボードを閉じるとレーザーが出ないので、Float が自分で「指しているか」を見る。タイマーごと（ダッシュボードを閉じている間。下の「VR のタイマー」の 50 ms、レーザーが出ている間は 11 ms）に、`GetDeviceToAbsoluteTrackingPose` で左右のコントローラーの姿勢を取り、`IVRRenderModels::GetComponentState` で得たモデルの `tip`（SteamVR のレーザーが出る所、コントローラーごとに 1 回）を掛けて、その -Z 方向の線と窓（空間・手・つかんでいる間はそれぞれの今の置き場所、幅 `VrWidth` / `VrHandWidth`、高さはページの縦横比）の交点を求める（`vr_pose.h` の `Hit`）。150 ms 指し続けたら窓に `VROverlayFlags_MakeOverlaysInteractiveIfVisible` を付ける。これで SteamVR がシステムのレーザー（ダッシュボードと同じもの）を出し、マウスのイベントが今までと同じ経路で来る。ゲームはその間コントローラーの入力を受けないので、クリックがゲームの操作にならない。外す判定は余裕を持たせる（線が縁から 10 cm、SteamVR の `MouseMove` が 1.5 秒以内、トリガー・つかむ・キーボードのどれも使っていない状態が 400 ms）。腕を振って窓を横切っただけでは出さない（150 ms）。判定は `vr_pose.h` の `Aim` で、`tests/vr` が確かめる。毎フレームの仕事は姿勢の取得と 2 本の線の交点だけ |
| 日本語入力 | SteamVR のキーボードは英字だけで、日本語の変換がない。そこで確定した文字を Float が変換する。ローマ字→ひらがなは Microsoft IME の綴りの共通部分（`src/kana.h`、表と、促音（子音の重ね・`tch`）と「ん」（子音の前・語末・`nn`・`n'`。`nn` の後に母音か y が来たら「ん」＋な行：konnichiha・onna）の規則。`tests/kana` が確かめる）。打った文字が全部ローマ字として読めるときだけ変換するので、英語・URL・大文字入りはそのまま。かな→漢字は自前の辞書を持たず、Windows の `Windows.Data.Text.TextConversionGenerator`（PC の日本語 IME の変換。オフライン、どこにも送らない）に語ごとに聞く（非同期。VR の timer で状態を見る。1 語 2 秒まで）。この API の型は Windows SDK の `windows.data.text.h` から取るので、配布版（MSVC）にだけ入り、MinGW の確認用ビルドでは日本語 IME なしと同じ動きになる（`src/kanji.cpp`）。候補は新しい画面を作らず、操作バーのボタンの所に最大 5 つ並べる（一番目は入力欄に入れて色を変える。選ぶまで Enter しないので、変換が違っても送られない）。打ったままの文字をいつも最後に置くので、英語のつもりのローマ字（tokyo など）もすぐ戻せる。自前のキーボードは作らない（SteamVR のキーボードと同じものを描く手間と重さに見合わない） |
| 見ていない窓は更新しない | 窓の取り込みはコマが変わるたびに届き（動画なら毎コマ）、そのたびに GPU で 1 回コピーし、`SetOverlayTexture` で SteamVR に渡す（SteamVR の側でもう 1 回コピーされる）。窓がヘッドセットの視野の外にある間はこの 2 つをやめる。視野の判定は毎フレーム、ヘッドセットの姿勢の -Z から窓の中心への角度から、窓を囲む球の見かけの半径を引いたものが円錐の半角より小さいか（`vr_pose.h` の `InView`）。半角は最初に一度、`GetProjectionRaw`（両目の上下左右の正接）の対角と `GetEyeToHeadTransform` の傾き（ディスプレイが外へ向いている機種）に 15° を足す（`ViewCone`。頭を素早く回しても、次の確認（コマが届いたとき、またはタイマーの 50 ms）までに見える範囲に入る分）。視野の外でもフレームプールからは毎回いちばん新しいコマを取り、それ 1 枚を閉じずに持つ（プールのバッファは 2 枚なので、もう 1 枚に次のコマが入る）。視野に戻ったフレームでそれをコピーするので、止まっている動画や一時停止のページでも、戻った瞬間に今の絵になる。窓の大きさが変わったコマはプールを作り直すために視野の外でもコピーする。ヘッドセットの装着センサー（`Standby`）は使わない：センサーのない機種で、じっと見ているだけで止まるおそれがあるため。ページの描画・動画のデコード・音は止めない（デスクトップの窓は見えたまま。音も続く）。画質（テクスチャの大きさ）は窓の大きさのまま：縮めるには GPU でもう 1 回描く必要があり、その分コピーより重い |
| VR のタイマー | 窓のコマは `FrameArrived` で来るので、タイマー（`kVrTimer`）の仕事は SteamVR のイベント（レーザーのマウス、キーボード、終了）と、ゲーム中に指しているか・手首を見ているかの判定だけ。レーザーが出ている・ダッシュボードが開いている・トリガーやつかむ・キーボードを使っている・SteamVR のマウスが 1.5 秒以内に動いた間は 11 ms（約 90 Hz、ポインターが滑らかに動く）、それ以外は 50 ms（約 20 Hz）。指してから出るまでの 150 ms、手首を見てから出るまでの 150 ms の判定には 50 ms ごとで足りる。姿勢（`GetDeviceToAbsoluteTrackingPose`）は 1 回のタイマー・1 コマにつき 1 回だけ読み、レーザー・手首・視野の判定で使い回す |
| ダッシュボード | `CreateDashboardOverlay` で SteamVR のダッシュボードに「Float」のタブを作り、同じテクスチャを映す（タブを開いている間だけ更新する。開いた瞬間に最後のコマを渡す）。タブのアイコンは `IDI_APP` を 64×64 で描いて `SetOverlayRaw` で渡す |
| レーザー操作 | 両方のオーバーレイに `VROverlayInputMethod_Mouse` と `SetOverlayMouseScale`（＝ページの実ピクセルの大きさ）を設定し、`PollNextOverlayEvent` で `VREvent_Mouse*`・`VREvent_ScrollDiscrete` を受ける。SteamVR の座標は左下原点なので上下を返し、`RasterizationScale × ZoomFactor` で割って CSS px にする。ページへは DevTools プロトコルの `Input.dispatchMouseEvent`（`CallDevToolsProtocolMethod`）で渡す：ブラウザーの入力経路を通るので `isTrusted` で、WebView2 を窓のまま載せた今の構成でも動き、実際のマウスカーソルは動かさない。トリガー（左ボタン）だけを使い、他のボタンは SteamVR に残す。手の揺れでクリックがドラッグや選択にならないよう、トリガーを引いたらページへは何も送らず（`vr_pose.h` の `Press`）、離したら引いた点でクリック、遊び（約 1°、窓の上で 1 cm 以上）を超えたら引いた点で押してからドラッグ、動かさずに 0.6 秒で引いた点で右クリック（レーザーには右ボタンがないため。長押しの判定は VR のタイマー）と決めてから送る（#7・#8）。VR からの右クリックで WebView2 が `ContextMenuRequested` を出したら（ページが自分のメニューを出さなかった）、PC の画面のメニューは出さず VR の中のメニューを開く。目の前のオーバーレイは SteamVR がレーザーを出している間（ダッシュボードを開いている間）だけ操作できる |
| 操作バー | OpenVR 2.x にはオーバーレイを別のオーバーレイに相対して置く API が無いので、タブ用に別のテクスチャ（ページ＋その下の操作バー）を作る。ページはキャプチャの最後のコマから GPU 上でコピー（タブを開いている間だけ）、操作バーは GDI で描いて `UpdateSubresource`（大きさが変わったときとレーザーが乗るボタンが変わったときだけ）。文字はユーザーの UI フォント（`lfMessageFont`）。タブのマウス座標はページの実ピクセル＋その下の操作バーの高さで、下端から操作バーの高さまでが操作バー。ボタンはトリガーを離したときに動く。「戻る」「VR終了」はタイマーの外で動かすため窓へのコマンドとして送る |
| キーボード | SteamVR のキーボード（`ShowKeyboardForOverlay`、モーダル）。確定（`VREvent_KeyboardDone`、オーバーレイとグローバルの両方に届くので 1 回だけ処理）で `GetKeyboardText`。検索ボタンからならアドレスバーと同じ `Navigate`。ページの入力欄からなら、float.js がクリックされた入力欄を `edit:1:<今の文字>`（複数行は `edit:0:`）で知らせ、ホストは**直前 2 秒以内にレーザーでクリックしたときだけ**キーボードを開く（PC のマウスのクリックでは開かない）。確定した文字は、欄を全選択してから DevTools プロトコルの `Input.insertText` で入れ（ページには本物の入力として届く）、1 行の欄では `Input.dispatchKeyEvent` で Enter を押す |
| 終了・再接続 | SteamVR の終了（`VREvent_Quit`）を受けたら `AcknowledgeQuit_Exiting` を返し、VR 表示を止めて DLL を解放する。Float は動き続ける。VR がオンの間（表示中または待ち）は 3 秒ごとに `vrserver.exe` をプロセス一覧（Toolhelp）で探す：表示中に消えた・別の PID になった（落ちた・再起動した）なら外し、待ち中に見つかればつなぐ。`VREvent_Quit` を出した `vrserver.exe` が消えるまではつながない（アプリ種別 Overlay で終了中の SteamVR につなぐと終了を止めてしまう）。つなげなかった（起動途中など）同じ PID は 15 秒おきに試す。メニュー・`--vr` は `VR_Init` が SteamVR を起動するが、`VrOverlay=1` での起動と再接続は SteamVR が動いているときしかつながない（ゲームを遊ばない日に SteamVR を勝手に起動しない） |
| 負荷の計測 | 軽さの物差しは、Float を出したことでゲームの GPU 時間と SteamVR の合成の GPU 時間がどれだけ増えるか（VRChat は GPU で詰まりやすい）。メニューの「VR：負荷を計測」で、10 秒ずつ「出す・視界外・隠す・隠す・視界外・出す」と切り替え、同じ遊び方の中で差を取る（外から別の道具で測るより、ワールドや視点の違いの影響が小さい。どの状態も真ん中を挟んで 2 回なので、遊んでいる間のゆっくりした変化は打ち消し合う）。視界外は V-4 と同じ（`InSight` が偽：コピーも送信もしない、ページは描く）、隠すときはオーバーレイを `HideOverlay`、WebView2 を `put_IsVisible(FALSE)`（ページの描画が止まり、取り込みのコマも来ない）。視界外と隠すの差が、視界外でもページの描画を止めたとき（#13 P1）に減らせる分の見込みになる。フレームの時間は `IVRCompositor::GetFrameTimings`（直近 128 フレーム）を 0.5 秒ごとに読み、フレーム番号で重ならないように数える。Float の GPU 使用率と VRAM は PDH の `GPU Engine(*)\Utilization Percentage` と `GPU Process Memory(*)\Dedicated Usage` / `Shared Usage`（タスク マネージャーと同じ数え方）を、インスタンス名の `pid_<数>` で Float のプロセスに絞って 1 秒ごとに足す。`pdh.dll` は測る間だけ読み込む。Float のプロセスは 2 つの窓の和集合（`FloatProcessSet`）：この窓ともう一方の窓のホスト（窓のクラス名で見つけ、同じ exe のものだけ）、`GetProcessInfos`、それらの子の `msedgewebview2.exe`。PID と起動時刻の組で 1 回ずつ数え、子は親より後に起動したものだけ（PID の使い回しを除く）。同じ 1 秒ごとに、各プロセスの WS・専有 WS・コミット・ページフォールト・CPU 時間（`GetProcessMemoryInfo`、`GetProcessTimes`）を足し、前の 1 秒との差から CPU とページフォールトの率を出す（両方で読めた同じプロセスだけ）。取り込みは、プールから取ったコマ（`Arrived`）、コピー（`Frames`）、`SetOverlayTexture` の数を段ごとに数える。動画は 1 秒ごとに `__float.stats()` を呼び、float.js が再生中の動画（なければ最初のもの）の `currentTime` と `getVideoPlaybackQuality()`・`videoWidth`/`videoHeight` を `vstats:` で送り、子フレームにも同じことを頼む（子フレームからの `vstats:` は数字だけの形のときだけ上へ送る。Float は測っている間だけ受け取る）。数の扱い（中央値・95 パーセンタイル・差の文）は `src/vr_bench.h` にまとめ、`tests/vrbench` が Linux で確かめる |
| 隠れた窓 | VR 中は Float の窓がゲームの窓の後ろになりやすい。Chromium は隠れた窓の描画をやめるので、x64 版（VR 対応）ではいつも `CalculateNativeWinOcclusion` を無効にする。VR を有効にしたときだけにすると、動画の窓と Discord の窓で引数が食い違ってブラウザーを共有できず（4.6）、起動後にメニューで VR を有効にしても次の起動まで効かない。代わりに VR を使わないときも、完全に隠れた窓の描画は止まらない（既定は最前面なので隠れない。最小化すれば止まる） |

キャプチャは窓の合成結果を取る方式、入力は DevTools プロトコルで渡す方式なので、WebView2 を窓ではなく
ビジュアルとして載せる構成に変えなくても VR で見て操作できる。

### 4.6 Discord の窓

VR で遊びながら Discord のテキスト（サーバーのチャンネル・DM・通知）を読み書きするための、2 つ目の Float の窓（`Float.exe --discord`）。
中身は Discord 公式のウェブ版で、Float はページの外側だけで軽くする。ユーザーのトークンで動く自作クライアント（self-bot）や、
クライアントの改造（BetterDiscord の類）は Discord の規約に反し、アカウントが止められるおそれがあるので使わない。
Discord のデスクトップ版（Electron、自前の Chromium 一式）を閉じてこの窓で代わりにすれば、WebView2 のブラウザーのプロセスを動画の窓と共有する分だけ軽い。

| 部分 | 内容 |
|---|---|
| 別のプロセス | 窓ごとにプロセスを分ける（Float は 1 つの窓に 1 つの WebView2 という作り。動画の窓のコードを変えずに済む）。窓のクラス名を分け（`FloatPiPWindow` / `FloatDiscordWindow`）、`--discord` が 2 回目なら最初の窓を前に出して終わる。メニューの「Discord を開く」「動画の窓を開く」は、相手の窓があれば前に出し、なければ `Float.exe`（`--discord`）を起動する |
| 設定 | 同じ Float.ini の `[Discord]` に、窓ごとのもの（位置・大きさ・最前面・不透明度・縦横比・最後のページ・VR の表示・置き場所・幅）だけを書く。軽さや VR の振る舞いの設定は `[Float]` を共有する。既定は 720×600 の窓（画面の右上。Discord のサーバー一覧とチャンネル一覧は合わせて約 310 px より細くならないので、その横にメッセージが読める幅）・縦横比の固定なし・VR では左手（幅 26 cm、手首を見ると出る） |
| WebView2 | 同じデータフォルダーで、プロフィールだけ「Discord」に分ける（`CreateCoreWebView2ControllerWithOptions`）。ログイン・Cookie・保存データは動画の窓と別、ブラウザー・GPU・ネットワークのプロセスは共有（2 つ目の窓の増分はレンダラーとホストだけ）。同じデータフォルダーの WebView2 は起動引数が同じでないと作れない（`ERROR_INVALID_STATE`。環境は作れて、コントローラーを作る段階で失敗する）：引数は窓の種類や VR の設定で変えない（4.5「隠れた窓」）。引数が変わるのは片方の窓を開いたまま Float.ini の `MemorySaver`・`MediaBufferMB`・`BrowserArgs` を変えたときだけで、そのときは両方を閉じて開き直すよう案内する。追跡防止は「バランス」（ログインの hCaptcha などを止めないため。Discord が読み込む第三者のものはもともと少ない） |
| Discord だけ | トップレベルの移動（`NavigationStarting`）と新しい窓（`NewWindowRequested`、ユーザーの操作のときだけ）で、Discord 以外（`discord.h` の `IsDiscordPage`：ホスト名の完全一致、`@` やバックスラッシュでの偽装を除く）は取り消して動画の窓へ送る。送るのは WebView2 のハンドラーの外（`WM_APP_CMD`）で、`WM_COPYDATA`（`SendMessageTimeout` 3 秒）。動画の窓は http(s) の URL だけを受け、`Navigate` する（YouTube なら軽いプレイヤーになる）。動画の窓がなければ `Float.exe "<URL>"` を起動する（`"` と `\` は % エンコードして 1 つの引数にする） |
| 軽くする | `BlockAds` の仕組みで、利用状況の計測（`/api/v*/science`）・計測値（`/api/v*/metrics`）・エラー報告（`/error-reporting-proxy/`）に Float が 204 を返す（同じオリジンなので、アプリは成功と見て再送しない）。`Emulation.setEmulatedMedia` で `prefers-reduced-motion: reduce`：Discord の「動きを減らす」は既定で OS の設定に従うので、アニメーションが減る。GIF の自動再生・アニメーション絵文字は Discord の設定（アクセシビリティ）でユーザーが切る（Float はアカウントの設定を操作しない）。フォーカスがない 15 秒後のメモリの目標「低」（`TrimInBackground`）は動画の窓と同じで、VR で使う間（窓にフォーカスがない）はずっと「低」になる。YouTube 用の処理（プレイヤー・軽いホーム・Service Worker の掃除・`YouTubeClean`）はしない |
| 入力 | float.js は Discord の窓では、メッセージ欄（編集できる `role=textbox` の div）を 1 行の欄として知らせる：SteamVR のキーボードで確定すると Enter で送られる（日本語の候補は選んだときに Enter）。空の欄の文字（ゼロ幅の文字と末尾の改行）はキーボードに渡さない。VR の操作バーの「検索」は「移動」：Ctrl+K（DevTools プロトコルのキー入力）でクイックスイッチャーを開き、キーボードの文字を入れて Enter |
| 通知 | `ICoreWebView2Profile4::SetPermissionState` で `https://discord.com` の通知を最初から許可（Discord が許可を求める帯を出さない）。`PermissionRequested` でも Discord のページからの通知だけは許可する（S-3 の例外）。`ICoreWebView2_24::NotificationReceived` で受け、VR で表示中なら `Handled` にして VR の中に出す（Windows の通知を出さない）。VR の通知は頭に付けたオーバーレイ（`float.discord.toast`、幅 30 cm、目の前 65 cm の 14 cm 下、並び順 10）に、GDI で描いた 1 枚のカード（題と本文を 1 行ずつ、手首で出す窓なら「手首を見ると開きます」）を `SetOverlayRaw` で渡す。7 秒、または Discord の窓が視界に入ったら消す。手首を見て窓が出たときは `ReportClicked`（Discord のページがその会話を開く）、どちらも最後に `ReportClosed`。届いたときに窓が既に見えていれば出さない（`InSight`）。描くのは届いたときだけで、出ている間の負荷は VR のタイマーで時刻と視界を見るだけ |
| VR | オーバーレイのキーを `float.discord.window` / `.grab` / `.dashboard`（と `.toast`）に分け、ダッシュボードのタブ名は「Discord」。動画の窓と同時に VR に出せる（それぞれが SteamVR のオーバーレイのアプリ）。視野の外・手首を見ていない間は取り込みのコピーをしない（V-4・V-3e）ので、手を下ろしている間の Discord の窓の VR の負荷はほぼない |

### 4.7 VR 版（FloatVR.exe）

VRAM と GPU のフレーム時間を削り切るための、VR 専用の版。同じソースを `FLOAT_VR_EDITION` を付けてもう一度コンパイルした別の exe で（CMake の `float_executable`、x64 で VR が有効なときだけ）、違いは `kVrEdition`（`constexpr`）の分岐だけ。PiP 版の分岐はコンパイラーが落とす。

| 項目 | 内容 |
|---|---|
| なぜ別の exe | PiP の窓（最前面・半透明・クリックスルー・全画面）と VR に要る窓は逆向き：VR では窓は見えなくてよく、見えないことで描く大きさを VR に合わせられる（G-2）。同じ exe の設定にすると、両方の振る舞いを持ち続けることになり、VR 向けの Chromium の引数（G-5）も Float.exe と食い違う（同じデータフォルダーでは引数が同じでないと WebView2 を作れない：4.6） |
| 分けたもの | 設定とデータ（`FloatVR.ini`、`FloatVR\WebView2`）、窓のクラス（`FloatVRWindow` / `FloatVRDiscordWindow`：Discord の窓からのリンクは FloatVR の動画の窓へ）、SteamVR のオーバーレイのキー（`floatvr.*`）。Float.exe と同時に動き、互いに触らない |
| 画面の外 | VR に表示している間（`VrActive`）は、窓を仮想画面（全モニター）の右の外へ `SetWindowPos` で置き、見えない窓を持ち主にして（`GWLP_HWNDPARENT`：所有された窓はタスクバーにも Alt+Tab にも出ない）、`ITaskbarList::DeleteTab` でもタスクバーのボタンを消す（戻すときは持ち主を外して `AddTab`）。持ち主の窓は壊さない（持ち主を壊すと、所有された窓も一緒に壊れる）。窓は一瞬も隠さず、スタイルも変えない：はじめは `WS_EX_TOOLWINDOW` を付け（タスクバーが気づくように `SW_HIDE` → 変更 → `SW_SHOWNOACTIVATE`）、次に隠さずに付けてみたが、CI の self-test ではどちらも Windows.Graphics.Capture のコマが一度も届かなかった（取り込みを始めた直後に変えている）。所有された窓にしてからは普段どおり届く（1 秒に約 30 コマ、上限は G-4）。何が止めたのかは切り分けきれていない：所有された窓をあとからツールウィンドウにしたときは止まらず、持ち主を外して壊した直後にツールウィンドウにしたときは止まった。なので窓のスタイルと表示には手を付けない。窓は見えたままの扱いなので、WebView2 は描き続け、Windows.Graphics.Capture もコマを受け取る（CI の self-test で確認：画面の外の窓でもページの変化が取り込まれる）。隠れた窓の描画は `CalculateNativeWinOcclusion` を切ってあるので止まらない（4.5）。`SW_HIDE` や最小化と違い、DWM が窓の内容を作り続けるのがこの方法の要。`DWMWA_CLOAK` も使わない（隠した窓は取り込めない）。外にある間の位置は保存しない（`Float.ini` には PC の画面での位置）。画面の構成が変わったら（`WM_DISPLAYCHANGE`）外に置き直す |
| タスクトレイ | `Shell_NotifyIconW`（`NOTIFYICON_VERSION_4`）。クリック＝PC の画面に出して手前へ、右クリック＝窓と同じメニュー（先頭に VR の項目）。Explorer が再起動したら（`TaskbarCreated`）出し直す。外にある窓をメニューのために前に出したら、閉じたあと元の前面の窓（ゲーム）に戻す |
| GPU の優先度（G-3） | VR に出したら、`D3DKMTSetProcessSchedulingPriorityClass`（`gdi32.dll`。対象のプロセスは `PROCESS_SET_INFORMATION` で開く。下げることはできるが、Windows は他のプロセスのクラスを読ませないので、計測の JSON には下げたかどうか（`gpuYielded`）を残す）で WebView2 の GPU プロセス（`GetProcessInfos` の `COREWEBVIEW2_PROCESS_KIND_GPU`）と自分のプロセスを `BELOW_NORMAL` にする。Chromium の描画・動画のデコード・取り込みのコピーが、GPU の順番待ちでゲームより後になる。SteamVR の合成は SteamVR 自身の高い優先度のままなので影響しない。GPU プロセスはクラッシュなどで作り直されることがあるので、SteamVR を見張る 3 秒ごとの確認でもう一度下げる。ブラウザーのプロセスは動画の窓と Discord の窓で共有しているので、どちらかが VR に出れば両方に効く。`VrYieldGpu=0` で切れる（G-0 の計測で比べるため） |
| 描く大きさ（G-2） | 画面の外にある間は、ページをヘッドセットが見せられる分の画素だけで描く。窓の幅 w m・頭からの距離 d m なら、目の投影のタンジェントで w / d の幅を占め、ゲームはタンジェントの幅（`GetProjectionRaw` の r − l）を `GetRecommendedRenderTargetSize` の幅（SteamVR のスーパーサンプリング込み）で描くので、要る画素は (w / d) × 幅 / (r − l)。手に付けた窓は 40 cm で見るとする。これに `VrPixelDensity`（%）を掛け、PC の画面でのページの幅に対する割合を 1/8 刻みで切り上げる（下限は 320 画素か 1/8、上限は 1：PC の画面より細かくはしない）。頭の小さな動きで描き直しが続かないように、小さくするのは今より 1/8 と 1/4 以上下回ったときだけ（大きくするのはすぐ）。1 秒ごとに計算する（`vr_pose.h` の `PictureScale`）。割合 k を変えるときは、窓のページの部分を k 倍にし、WebView2 の `RasterizationScale` を DPI × k にする（`ShouldDetectMonitorScaleChanges` は切る）。CSS の幅は変わらず（レイアウトも文字の折り返しも PC の画面と同じ）、`devicePixelRatio` だけが k 倍になる。YouTube などは動画の画質をプレイヤーの実画素で選ぶので、見えない細かさの動画を取らなくなる（デコードも軽くなる）。PC の画面に出すとき（「PC の画面にも出す」・VR を止める）は k = 1 に戻す。PC の画面での大きさは別に持っておき（割合から逆算しない：丸めで 1 画素ずつずれない）、`Float.ini` にはそちらを保存する。オーバーレイの絵が倍の細かさだと SteamVR はミップマップなしで縮めるので文字がちらつくが、ちょうどの細かさにすればそれも消える |
| 更新の頻度（G-4） | 取り込みの新しいフレームは、次に送ってよい時刻の 2 ms 前までコピーしない。次の時刻は前の予定の時刻＋`1000 / VrMaxFps`（#13 P2 から。それまでは前に送った時刻から数えていて、遅れて来たコマの分だけ間隔が延びた）（V-4 の「見ていない間はコピーしない」と同じ仕組みで、最新の 1 枚を取り込みのプールに持っておく）。時刻は `QueryPerformanceCounter`（`GetTickCount64` の 16 ms 刻みでは 30 fps の間隔が揺れる）。2 ms 早めにしているのは、フレームの届く間隔が少しずつずれるため（ちょうどにすると 60 fps の動画で 2 枚に 1 枚ではなく 3 枚に 1 枚になることがある）。持っている 1 枚は次のフレームか VR のタイマーで送られる。省けるのは FloatVR の GPU のコピー（窓の大きさ 1 枚分）と SteamVR がテクスチャを受け取って合成し直す分。Chromium の描画そのものは減らない（Windows 11 24H2 の `MinUpdateInterval` で取り込みの間隔を伸ばしても、描画は 60 fps のまま）。G-0 の計測の JSON に、見せている間に送った 1 秒あたりの枚数（`picturesPerSecond`）を残す |
| 休ませる（#13 P1） | 視界外では V-4 で取り込んだ絵のコピーと送信はやめているが、ページの描画・合成と取り込み自体は続いていた（P0 の CI：視界外でもコマが毎秒 32 来て CPU 0〜2%、隠すと 0 コマ・0.0%）。画面の外にある FloatVR では、視界外で使っていない状態が 2 秒続いたら `put_IsVisible(FALSE)` でページを休ませる（2 秒は振り向いてすぐ戻るときに描画を止めたり始めたりしないため）。非表示の WebView2 は子の窓ごと隠れるので、その間に取り込む絵は Float の空の窓になる。そこで起こしたあとは、float.js が `visibilitychange` から 2 回の `requestAnimationFrame` で「描いた」（`vdrawn`）と知らせて 50 ms たつまで（知らせがなければ 1 秒）コピーせず、VR には休む前の絵を残す。その間と休んでいる間のトリガーは押さない（古い絵の上で押すと、動いた後の別の所を押す）。メモリ目標とは結び付けない（振り向くたびに LOW と NORMAL を行き来して解放と読み戻しを繰り返すため：メモリは `TrimInBackground` の 15 秒に任せる）。休ませると 5 分後から Chromium がタイマーを 1 分ごとにまとめる（音のないページ）ので、Discord の接続が切れないよう FloatVR では `IntensiveWakeUpThrottling` を切る（FloatVR は WebView2 のデータが別なので Float.exe と引数が違ってよい）。`TrySuspend`（スクリプトも止める）は使わない：CPU の上積みが小さく、Discord の接続と通知が止まる |
| 取り込みの上流（#13 P2） | G-4 は来たコマをコピーしないだけで、Windows はコマを毎回合成していた（ゲームと同じ GPU の仕事）。Windows 11 24H2 の `IGraphicsCaptureSession5::MinUpdateInterval`（宣言は手書き。IID とメソッドの順は Windows SDK のメタデータから作られた windows クレートで確かめた）で、表示中は `1000 / VrMaxFps` の 0.6 倍（30 fps で 20 ms：60 Hz で 2 フレームごと、120 Hz で 1 秒に 40、144 Hz で 48。正確な上限は `CopyDue`）、視界外は 250 ms にする。最初は `CopyDue` と同じ `1000 / VrMaxFps − 2` ms にしたが、コマは画面の更新に合わせて少しばらついて来るので、数 ms 早いコマが落ちて次は 1 間隔以上あとになり、CI で 1 秒に 30 送るはずが 22 になった（7952581）。3/4 では 25（eb48541）。あわせて `CopyDue` の刻みを、前に送った時刻からではなく前の予定の時刻から数えるようにした（`CopySent`：遅れて来たコマで間隔が延びていかない。前の絵から半間隔は空け、送るものがなく 1 間隔以上空いたら刻み直す）。間引きと刻みの組み合わせは、画面の更新（60・120・144 Hz、CI のようなばらつき）と VR のタイマー（11・50 ms）で模擬して選んだ。毎ティック計算し、変わったときだけ設定する。0 は Windows の元の値（開いたときに読んでおく）に戻す。使えない Windows では何もしない。休みが 1 分続いたら（P1）フレームプールとセッションを閉じて GPU のバッファ 2 枚を返し、起こすときに同じデバイス・同じ項目（`GraphicsCaptureItem`）で作り直す。D3D11 のデバイスと自前のテクスチャは残す（SteamVR がそのテクスチャをいつまで参照するか実機で確かめていないので、渡したものを消さない）。作り直しに失敗したら取り込みを最初から（新しいデバイス）。変わった部分（`IDirect3D11CaptureFrame2::DirtyRegions`）は負荷の計測の間だけ数え（面積の和、重なりは 1 回）、部分コピーはまだしない：SteamVR にはテクスチャ全体を渡すので、効くのは Float のコピー 1 回分だけ |
| 外したもの | 最前面・窓の不透明度・クリックスルー・四隅・サイズ・Alt+ホイール・縦横比のメニュー・全画面・VR のオン／オフ。メニューから消し、キー（`KeyToCommand`）と `OnCommand`（float.js からの要求）でも `PipOnly` で止める。キーはページへ渡る。窓はレイヤードにしない（`Opacity` はオーバーレイの不透明度だけ） |

### 4.8 更新の確認

起動するたびに 1 回だけ、起動から 5 秒後に別スレッドで GitHub のリリース一覧を問い合わせる
（最初のページの読み込みと競合させない。定期的な確認はしない）。

| 部分 | 内容 |
|---|---|
| 通信 | `winhttp.dll` をこのときだけ読み込み（`LoadLibraryEx`、System32 からだけ）、`GET api.github.com/repos/nbvftyujnbnm/Float/releases?per_page=30`。プロキシは Windows の設定に従う。タイムアウト 10〜15 秒 |
| 版の系統 | メジャー番号で分ける：**2.x = この版（このブランチ）、1.x = 汎用版（`general-1.x`、v1.0.0-beta.3 で保守を終了）**。他の系統のリリースは出さない |
| この exe の版 | リリースのビルドはリリースのタグ（`-DFLOAT_RELEASE_TAG`、release ワークフローが渡す。`project(VERSION)` と食い違うと CMake が止める）。それ以外（CI・手元）は `git describe --match "v2.*"` で履歴の中の最新タグを取り、それより新しいリリースだけを出す（タグが無ければ 2.x のリリースはすべて新しい）。`version.h` の `FLOAT_BASE_TAG` / `FLOAT_VER_LABEL` |
| 判定 | `update_rules.h`：GitHub の応答 JSON から最上位の `tag_name`・`draft`・`prerelease` だけを読み、SemVer 2.0 の順序で比べる。下書きと、正式版の exe ではプレリリースを除く。Windows に依存しないので Linux の CI で検証する（`tests/update/test.cpp`） |
| 知らせ方 | そのリリースで初めてなら、ページ下部に 8 秒の通知（`__float.notice`、クリックを妨げない）。その起動中はメニューの先頭に「新しいバージョン … をダウンロード...」。選ぶと既定のブラウザーでリリースのページを開く（Float はダウンロードをすべて止めるので、取得はブラウザーに任せる） |

### 4.9 操作

| 操作 | 内容 |
|---|---|
| Alt + ドラッグ / Alt + ホイール | 窓の移動 / 拡大縮小（±10%） |
| 右クリック | Float のメニュー（新しい版があればその案内、URL、サイト、移動、フィット、ミュート、全画面、最前面、縦横比、不透明度、位置、サイズ 320/480/640/960、クリックスルー、VR（SteamVR）に表示・目の前に移動・負荷を計測、設定ファイル、閉じる） |
| Ctrl+L / Alt+D / F6 | URL バー（URL でない入力は `SearchUrl` で検索）。Ctrl+Shift+V はクリップボードの URL を開く |
| F11 / Ctrl+F | 動画フィット。Esc で解除（URL バー・全画面も Esc で戻る） |
| Ctrl+T / Ctrl+M / Alt+Enter | 最前面 / ミュート / 全画面 |
| Ctrl+↑↓ / Ctrl+1〜4 | 不透明度 / 画面の四隅へ |
| Ctrl+Alt+F | クリックスルー（有効中はグローバルホットキー） |
| Alt+← → / Alt+Home / F5 | 戻る・進む / ホーム / 再読み込み |
| Ctrl+W / Ctrl+Q | 閉じる（位置・サイズ・URL を保存） |
| フィット中のキー | Space/K 再生・一時停止、←→ ±5 秒、J/L ±10 秒、↑↓ 音量、M ミュート、< > 速度、0〜9 位置（%）。画面に表示（OSD） |

### 4.10 セキュリティ

- ページからホストへのメッセージは `drag` などの決まった文字列だけを受け付ける。
  `edit:`（入力欄のクリック）は、直前 2 秒以内に SteamVR のレーザーでクリックしたときだけ SteamVR のキーボードを開き、
  確定した文字はそのページのフォーカス中の欄にだけ入る（ページから Float の操作やページの移動はできない）。
  さらにホスト側で**物理的なキー／マウスの状態**（Alt、Shift、左ボタン）を確認するので、
  ページのスクリプトだけでは窓を動かしたりメニューを開いたりできない。
- `WebView2Loader.dll`（MinGW ビルド）は exe と同じフォルダーからだけ読み込む（DLL 検索パス攻撃の対策）。
- 新しいウィンドウ要求は、ユーザーの操作による http/https のときだけ同じ窓で開く。ダウンロードはすべてキャンセルし、
  権限は自動再生だけ許可する（self-test の `security_*` で確認）。
- Float 自身の通信は起動時の更新の確認だけ（4.8）。応答からは版の番号（`[0-9A-Za-z.-]` だけ）しか使わず、
  ダウンロードも実行もしない。

### 4.11 設定ファイル（Float.ini）

`%LOCALAPPDATA%\Float\Float.ini`（UTF-16）。exe と同じフォルダーに `Float.ini` を置くと
**ポータブルモード**になり、設定と WebView2 のデータ（Cookie など）を `Float.data\` に保存する。

| キー | 既定値 | 内容 |
|---|---|---|
| `Topmost` | 1 | 最前面に固定 |
| `Opacity` | 100 | 不透明度（20〜100） |
| `AspectLock` | 1 | 縦横比を固定 |
| `FrameWidth` | 4 | リサイズ用の枠の太さ（0〜16、DIP） |
| `RestoreLastUrl` | 1 | 前回のページを開いて起動 |
| `StartPage` | youtube | スタートページ：`youtube` は YouTube の軽量ページ、`sites` は `[Sites]` のサイト一覧（汎用版 1.x と同じ）。メニューの「サイト」→「サイト一覧をホームにする」でも切り替わる |
| `HomeUrl` | （空） | 空ならスタートページ |
| `SearchUrl` | YouTube 検索 | URL でない入力の検索先（`%s` が語句） |
| `FullscreenToMonitor` | 0 | サイトの全画面をモニター全体にする |
| `MemorySaver` | 1 | WebView2 の補助プロセスをまとめて省メモリ（4.4 参照） |
| `TrimInFit` | 1 | フィット中は隠れたページ部分のメモリを手放す |
| `ThrottleInFit` | 1 | フィット中は隠れたページのアニメーション描画を 1 秒に 1 回にする |
| `TrimAfterLoad` | 1 | ページの読み込みから 10 秒後に補助プロセスのメモリを手放す |
| `TrimInBackground` | 1 | 別の窓で作業している間（15 秒後から）はメモリを手放す（VR の中で操作している間はアクティブ扱い） |
| `YouTubeClean` | 1 | YouTube のページから広告枠・宣伝・Shorts の棚とサムネイルのプレビュー再生をなくす |
| `BlockAds` | 1 | 広告と追跡の通信に、外へ出さずに空の応答を返す |
| `UpdateCheck` | 1 | 起動時に 1 回、新しい版を確認する（4.8 参照） |
| `YouTubePlayer` | 1 | YouTube の動画をプレイヤーだけのページで開く（4.4 参照） |
| `YouTubeHome` | 1 | YouTube のホームと検索を Float の軽量ページで開く |
| `HardwareDecodeOnly` | 1 | GPU でデコードできない動画形式をサイトに選ばせない |
| `BufferAhead` | 30 | 先読みの上限（秒、0 で無制限、最大 3600） |
| `MediaBufferMB` | 64 | MSE バッファ 1 本の映像の上限（MB、超えたら再生済みから捨てる。0 で Chromium の既定 150） |
| `MaxVideoHeight` | 720 | 画質の上限（動画の高さ、0 で無制限） |
| `VrOverlay` | 0 | 起動時に SteamVR のオーバーレイに表示する。SteamVR が動いていなければ起動を待つ（4.5 参照） |
| `VrWidth` / `VrDistance` | 80 / 150 | VR に表示する幅と、目の前に置く距離（cm） |
| `VrAttach` / `VrHandWidth` | 0 / 24 | VR の置き場所（0 空間・1 左手・2 右手）と、手に付けたときの幅（cm） |
| `VrPlace` | （空） | 空間で、つかんで動かした置き場所（3×4 行列）。空なら目の前 |
| `VrInGame` | 1 | ゲームの中でも、コントローラーで Float を指すとレーザーが出る |
| `VrGlance` | 1 | 手に付けた窓は、手首を顔へ向けて見たときだけ出す |
| `VrJapanese` | 1 | SteamVR のキーボードのローマ字を日本語 IME で変換し、候補を操作バーに出す |
| `VrYieldGpu` | 1 | FloatVR：VR 表示中は WebView2 の GPU プロセスと自身の GPU の優先度を下げ、ゲームを先にする（4.7） |
| `VrMaxFps` | 30 | FloatVR：SteamVR に送る絵の 1 秒あたりの上限。0 で上限なし（4.7） |
| `VrRestAway` | 1 | FloatVR：視界外で使っていない状態が 2 秒続いたらページの描画を止める（4.7） |
| `VrPixelDensity` | 100 | FloatVR：VR の間、ページをヘッドセットの画素密度の何 % で描くか。0 で窓の大きさのまま（4.7） |
| `StrictTracking` | 1 | トラッキング防止を「厳格」にする。広告・計測用フレームが読み込まれず、ニコニコ動画で専有メモリ 274 → 169 MB、プロセス 14 → 6 個 |
| `BrowserArguments` | （空） | WebView2 に渡す追加の Chromium 引数。`--enable-features` / `--disable-features` は Float の既定と合成され、同じ機能は後の指定が優先 |
| `DevTools` | 0 | F12 で DevTools を開けるようにする |
| `[Sites]` | YouTube ほか | メニューとスタートページに出すサイト（`名前=URL`） |

## 5. ビルドと配布

| 方法 | 成果物 |
|---|---|
| MSVC（推奨・CI のリリース） | `Float.exe` 単体（`WebView2LoaderStatic.lib` を静的リンク） |
| MinGW-w64（Linux からのクロスビルドにも対応） | `Float.exe` + `WebView2Loader.dll` |
| x64 で VR が有効なとき（既定） | 上に加えて `FloatVR.exe`（4.7。同じソースを `FLOAT_VR_EDITION` で） |

- CMake が WebView2 SDK（NuGet パッケージ）を SHA-256 検証付きで取得する。必要なのはヘッダーとローダーだけ。
- GCC は `__declspec(uuid)` を持たないので、`WebView2.h` からインターフェース ID を抽出して
  `__CRT_UUID_DECL` を生成する（`cmake/webview2.cmake`）。
- 再頒布物には WebView2 SDK のライセンス（`WebView2-LICENSE.txt`）を同梱する。

## 6. テスト

| テスト | 内容 |
|---|---|
| `tests/fit/run.js` | float.js を実際の Chromium（Playwright）で検証。変形した祖先・CSP・クロスオリジン iframe・Shadow DOM・遅れて現れる動画・動画なし・キー操作・ジェスチャー |
| `Float.exe --selftest <dir>`（`-DFLOAT_SELFTEST=ON` のときだけ組み込み） | Windows 上で本物の窓と WebView2 を操作。フィット、縦横比の追従、不透明度、クリックスルー、元に戻す処理、スタートページを確認し、再生中のメモリ使用量（ホスト＋WebView2 の全プロセス）も記録。VR 表示のキャプチャ（SteamVR なしで、窓のコマがテクスチャに届くか）と、SteamVR の起動待ちへの出入りも確認する。セキュリティの設定（新しいウィンドウ・ダウンロード・権限・パスワード保存など）は、ページから実際に要求して確かめる。結果 JSON とスクリーンショットを出力 |
| `tests/discord/test.cpp` | Discord の窓に残すページ（`discord.h`）：Discord のホスト、リンク・添付ファイル・ヘルプ、似せたホスト名（`discord.com.evil.example`・`evildiscord.com`・`discord.com@evil.example`・バックスラッシュ）。spec ワークフローで実行 |
| `FloatVR.exe --selftest <dir>` | VR 版を Windows 上で：設定とデータが `FloatVR` の下、起動すると SteamVR の起動待ち（CI に SteamVR はない）、メニューに PiP の項目がなく、PiP のコマンドを送っても窓が最前面・半透明・クリックスルーにならない。取り込みだけで VR 表示の状態にして、窓が画面の外に出てタスクバーと Alt+Tab から外れ（所有された窓）、取り込みがページの変化（緑）を受け取ること。GPU の優先度（G-3）：WebView2 の GPU プロセスを下げられたこと（Windows は他のプロセスのクラスを読ませない：0xC0000022。下げる呼び出しが成功したかで見る）と、FloatVR 自身が「通常より下」。画素を半分にしたとき（G-2）ページの CSS の幅は同じで、devicePixelRatio と取り込みの幅が半分になること。毎フレーム変わるページで SteamVR に送る絵が `VrMaxFps` 以下（G-4）。視界外にして 2 秒でページが休み（取り込みのコマが来ない、休み中のトリガーは押さない）、視界に戻すと最初にコピーする絵がページ（休み中の空の窓ではない）でクリックが効くこと、VR の中でトリガーを引いている間は背面扱い（LOW）が解けること（#13 P1）。休みが続くと取り込みのフレームプールを手放し、起こすと作り直して最初の絵がページ、Windows 11 24H2 以降では取り込みのコマが `VrMaxFps` と視界外の 1 秒 4 コマまでに間引かれること（#13 P2）。「PC の画面にも出す」で元の場所と大きさ、もう一度で外、VR を止めると元の場所と大きさ |
| `Float.exe --discord --selftest <dir>` | Discord の窓を Windows 上で：開いたまま、同じデータフォルダーで動画の窓（`--selftest-peer <dir>`、VR オンの設定）を開き、WebView2 を作れたこと（`peer.json`、discord_shared_browser）。プロフィール「Discord」、`prefers-reduced-motion`、メッセージ欄が 1 行扱い、Discord 以外のページ・新しい窓が動画の窓へ送られること、通知が最初から許可され `new Notification` が Float に届くこと（ここまでネット不要で必須。ページは Float が返す `https://discord.com/_float/test`）。VR の通知の絵を `discord-toast` に保存。動画の窓を並べて、2 つの窓のプロセスを重複なく数えることと、動画の窓が LOW の印を付けているときだけ共有のプロセスまで解放すること（#13）。そのあと discord.com のログイン画面を開き、計測の送信に Float が 204 を返すこと（開けたときだけ必須） |
| `tests/kana/test.cpp` | 日本語入力のローマ字→ひらがな（`kana.h`）：拗音・促音・「ん」の規則、ローマ字でないもの（英語・URL・大文字）をそのままにすること。spec ワークフロー |
| `tests/vrbench/test.cpp` | VR の負荷の計測の数（`vr_bench.h`）：中央値と 95 パーセンタイル、重なって読んだフレームを 1 回だけ数えること、PDH のインスタンス名から PID とエンジンの種類を読むこと、差の文。spec ワークフロー |
| VR の負荷の計測（メニュー「VR：負荷を計測」） | SteamVR と GPU のある実機で：Float を出したとき・視界外・隠したときのゲーム・合成の GPU 時間と、Float の全プロセスの GPU 使用率・VRAM・メモリ・CPU。結果は `vr-bench-*.json`（手順は [MEASUREMENTS](MEASUREMENTS.md) の「VR の負荷の測り方」）。CI の self-test は、SteamVR なしの取り込みだけで同じ計測を短く回して 3 つの状態のメモリ・CPU・取り込みの数を確かめ（`vr_bench_states`）、2 つの窓のプロセスの数え方を確かめ（`processes_both_windows`）、Windows の GPU カウンターを読めるかを記録する（`gpu_counters`） |
| `tests/vr/test.cpp` | VR の窓の置き場所の計算（`vr_pose.h`）：つかむ・動かす・ひねる・押す／引く・頭の方へ向け直す・`VrPlace` の読み書き、レーザーの当たりと出し入れ、視野の判定。SteamVR なしで g++ だけで動く（spec ワークフロー） |
| GitHub Actions | MSVC（x64 / ARM64）ビルド、Windows 実機での self-test、MinGW クロスビルド、Chromium テスト |
| `tests/memory/run.ps1` / 開発版の `bench.cmd` | 再生中のメモリ計測（CI と実機）。結果は [MEASUREMENTS.md](MEASUREMENTS.md) |
| `run.ps1` の `default+vr` / `default+vr-away` | VR 表示の Float 側の重さ：再生中に窓の取り込み（D3D11 と Windows.Graphics.Capture、コマごとの `FrameArrived` と GPU コピー、50 ms のタイマー）を動かしたときと、視野の外の扱い（コピーなし）のとき。SteamVR は CI にないので、SteamVR への送信とその先は含まない（`--vr-capture` / `--vr-away`） |
| `run.ps1` の `default+vr+discord` | 2 つの窓（#13）：`default+vr` に Discord の窓を並べたとき（`--with-discord`：同じ WebView2 のブラウザーで Discord の窓を開き、Float が配る Discord のオリジンのページを出す。ネットワークもログインもなし）。Discord の窓のホストも合計に入れる（WebView2 のプロセスはこの窓のブラウザーのものなので、木に入っている）。ブラウザーの引数が違う窓はブラウザーを共有できないので、`local-mse`（`--allow-file-access-from-files`）では測らない |
| `run.ps1 -Minutes N` / 開発版の `long.cmd` / `memory-long.yml`（手動） | 再生を続けたときの増え方。10 秒おきに N 分、プロセスの種類ごとの確保量と、動画の再生済み・先読みのバッファ量を `series.csv` に記録する。`local-mse` は同じテスト動画を MSE で流し続けるページ |

## 7. 既知の制約と今後

- DRM 保護されたサイト（Netflix など）が再生できるかは WebView2 ランタイム次第（未検証）。
- フィット中はサイト独自の UI（画質設定、広告スキップなど）が隠れる。Esc で戻すか、サイトの全画面ボタンを使う。
- 閉じた（closed）Shadow DOM の中の動画は検出できない。
- 広告ブロックは持たない（軽さと互換性を優先）。
- 今後の候補は [ROADMAP.md](ROADMAP.md)。
