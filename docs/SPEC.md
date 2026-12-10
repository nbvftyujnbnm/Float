# Float 仕様書

Float が**満たすべきこと**をまとめた文書。プルリクエストはこの仕様に照らしてレビューし、
CI が各項目を自動で検証する（7 章）。

- 仕様を変える変更は、**同じプルリクエストでこの文書も更新する**。
  3〜5 章の表は CI（`tests/spec/check.py`）がコードと突き合わせるので、更新漏れは CI が失敗する。
- 設計の理由は [DESIGN.md](DESIGN.md)、今後の計画は [ROADMAP.md](ROADMAP.md)。

## 1. 目的と前提

| 項目 | 内容 |
|---|---|
| 目的 | YouTube を画面の隅の小窓（PiP）で見るための、**最も軽い**再生専用ブラウザ（2026-12-09 に YouTube 特化へ転換）。どのサイトでも使え、`StartPage=sites` でスタートページをサイト一覧にすれば汎用版と同じ使い方になる（汎用版 1.x は 2026-12-10 にこの版へ統合し、v1.0.0-beta.3 で保守を終えた） |
| 対応 OS | Windows 10 / 11（x64・ARM64） |
| エンジン | OS 同梱の Microsoft Edge WebView2 Runtime（Evergreen）。Chromium は同梱しない |
| 想定機 | 一般的なノート PC（4〜8 コア、8〜16 GB、内蔵 GPU、バッテリー駆動あり） |
| 配布物 | `Float.exe` 1 本（MSVC 版）。MinGW 版は `WebView2Loader.dll` が付く |
| 優先順位 | 軽さ ＞ YouTube での使いやすさ ＞ 他のサイトでも動くこと ＞ 機能の多さ |

## 2. 機能要件

検証欄：**fit** = `tests/fit/run.js`（Chromium）、**self** = `Float.exe --selftest`（Windows 実機の WebView2）、
**mem** = `tests/memory/run.ps1`、**spec** = `tests/spec/check.py`、**vr** = `tests/vr/test.cpp`（VR の置き場所の計算）、**kana** = `tests/kana/test.cpp`（ローマ字→ひらがな）、**手動** = 自動テストなし。

### 2.1 窓

| ID | 要件 | 検証 |
|---|---|---|
| F-W1 | 枠なしの窓。周囲の細い枠（`FrameWidth` DIP）でサイズ変更できる | 手動 |
| F-W2 | Alt + ドラッグで移動、Alt + ホイールで ±10% 拡大縮小（画面の隅に近い角を固定） | fit（gestures） |
| F-W3 | 既定で常に最前面。Ctrl+T で切り替え | self（shortcut_map） |
| F-W4 | 縦横比を固定。フィット中は動画の解像度に合わせる。枠の辺をドラッグしたときに変わるもう一方の向きは、画面の端に近い側の辺を動かさない（画面の隅に置いた窓は隅に残る。F-W2 と同じ） | self（aspect_message, window_follows_video_aspect, aspect_sizing_keeps_corner） |
| F-W5 | 不透明度 20〜100%（Ctrl+↑↓）。100% のときは Layered ウィンドウにしない | self（opacity_blends_webview） |
| F-W6 | クリックスルー（Ctrl+Alt+F）。有効中だけグローバルホットキーで解除できる | self（clickthrough_on / off） |
| F-W7 | Ctrl+1〜4 で作業領域の四隅へ（端から 16 DIP。初めての起動で右下に開くときと同じ）。メニューからサイズ 320 / 480 / 640 / 960 | self（aspect_sizing_keeps_corner）＋手動 |
| F-W8 | Alt+Enter でモニター全画面。サイトの全画面は既定で窓の中に収める（`FullscreenToMonitor`） | 手動 |
| F-W9 | 最小化中は描画を止め、音声は続ける | mem（間接） |
| F-W10 | 位置・サイズ・最後の URL を保存し、次回それで起動する。窓を閉じたときのほか、Windows の再起動・シャットダウン・サインアウトで Float が開いたまま終わるときも保存する（`WM_ENDSESSION`：このとき `WM_CLOSE` は来ない） | self（config_saved_at_session_end）＋手動 |

### 2.2 動画フィット

| ID | 要件 | 検証 |
|---|---|---|
| F-F1 | F11 / Ctrl+F で、ページ内の最も大きい動画を窓いっぱいに表示する。Esc または配置失敗時は元の表示に戻す | fit（basic, unfit, inline layout conflict）, self（fit_layout, unfit_restores_page） |
| F-F2 | サイトごとの個別処理に頼らない。クロスオリジン iframe・開いた Shadow DOM・CSP 制限のあるページで動作し、選択中の iframe が移動したらフィットを再適用する | fit（iframe, shadow, csp） |
| F-F3 | ページの DOM を移動・削除しない。解除すると完全に元に戻る | fit（unfit: restored） |
| F-F4 | 動画が後から現れるページでは最大 10 秒待つ。選択した iframe から応答がない場合は最大 12 秒で iframe 自体の表示に切り替える | fit（late, none, sandboxed iframe） |
| F-F5 | フィット中のキー：Space/K、←→ ±5 秒、J/L ±10 秒、↑↓ 音量、M、< > 速度、0〜9 位置。画面に表示する | fit（keys） |
| F-F6 | フィットしていないときは、ページ自身のキー操作を奪わない | fit（unfit: page keeps its keys） |
| F-F7 | `ThrottleInFit` が有効なら、フィット中のページのアニメーションフレームは 1 秒に 1 回程度。解除すると元の頻度に戻り、`cancelAnimationFrame` も効く | fit（raf） |

### 2.3 ナビゲーション

| ID | 要件 | 検証 |
|---|---|---|
| F-N1 | Ctrl+L / Alt+D / F6 で URL バー。URL でない入力は `SearchUrl` で検索する | self（normalize_input） |
| F-N2 | Ctrl+Shift+V でクリップボードの URL を開く | 手動 |
| F-N3 | `StartPage=sites`（メニューの「サイト」→「サイト一覧をホームにする」）か `YouTubeHome=0` なら、スタートページに `[Sites]` のサイトを並べる。スタートページは、起動時に開くページがないとき（初回・`RestoreLastUrl=0`）とホーム（Alt+Home）で開く。`HomeUrl` があればそちらを開く | self（home_page：`StartPage=sites`） |
| F-N4 | 右クリックで Float のメニュー（テキスト入力中と選択中は標準メニュー）。ページが右クリックを自分で使うところ（動画の上、Discord の窓）では Shift + 右クリック | 手動 |

### 2.4 YouTube

| ID | 要件 | 検証 |
|---|---|---|
| F-Y1 | `YouTubePlayer` が有効なら、YouTube の動画・再生リストの URL（`watch`・`youtu.be`・`shorts`・`live`・`embed`・`playlist`。開始時刻 `t` と再生リスト `list` を引き継ぐ）は、Float のプレイヤーページ `https://float.example/watch` で開く。このページは exe 内から返し、外部に通信しない | self（youtube_urls, youtube_player_page） |
| F-Y2 | YouTube の中で動画を開いたとき（ページを読み込まない遷移）も、その履歴項目をプレイヤーページに置き換える。戻る／進むでは置き換えない | 手動 |
| F-Y4 | `YouTubeClean` が有効なら、YouTube のページ（プレイヤー以外）で広告枠・宣伝・Shorts の棚を表示せず、サムネイルにマウスを置いても動画のプレビューを始めない。クリックと `:hover` の見た目はそのまま。他のサイトには何もしない | fit（youtube clean） |
| F-Y5 | `BlockAds` が有効なら、広告の配信・計測と追跡用の通信（`browser.cpp` の `kBlocked` の宛先だけ）に、外へ出さずに空の応答を返す。再生・履歴・ログインの通信は止めない | mem（yt-home / yt-search） |
| F-Y6 | `YouTubeHome` が有効なら、YouTube のホーム・検索結果・登録チャンネル・チャンネル（`/@…`・`/channel/UC…`・`/c/…`・`/user/…` と、その動画・ライブ・再生リストのタブ）の URL と、`StartPage=youtube`（既定）のときのスタートページは、Float の軽量ページ `https://www.youtube.com/_float/home`（`?q=` 検索、`?ch=` チャンネル、`?tab=` 一覧）で開く。exe 内から返し、一覧は YouTube の API（`youtubei/v1`）から取る。ログイン中はホーム・登録チャンネル・最近見た、未ログインでは最近見た（Float で開いた動画、この PC のみ）を表示する。広告と Shorts は並べない。動画は F-Y1 のプレイヤーページで開く。`float=off` の付いた URL（ページ下の「YouTube のページで開く」）は YouTube 自身のページを開く。YouTube の Service Worker は使わない：起動時に www.youtube.com の Service Worker とそのキャッシュを消し（Cookie は残すのでログインは保たれる）、YouTube のページに登録させない（YouTube の 404 が軽量ページの代わりに出る原因になるため）。それでも軽量ページが 404 で終わったら、キャッシュを使わずに 1 回だけ読み直す | self（youtube_urls, youtube_light_page, youtube_no_worker）、fit（light） |
| F-Y3 | 埋め込みを拒否された動画（エラー 101 / 150 / 152 / 153）は、自動で YouTube の視聴ページを開く。この視聴ページは履歴のプレイヤーページと置き換わり、戻るではプレイヤーページの前のページに戻る（失敗するプレイヤーページに戻らない）。メニューでプレイヤーページと視聴ページを切り替えられる（こちらは履歴に足す） | self（youtube_watch_replaces_player）＋手動 |

### 2.5 VR（SteamVR オーバーレイ、x64 のみ）

| ID | 要件 | 検証 |
|---|---|---|
| F-V1 | Float の窓（URL バーと枠を除いた表示部分）を Windows.Graphics.Capture で D3D11 テクスチャとして受け取る。CPU へのコピーはせず、コマが届いたときだけ更新する。VR を使わない間は D3D11・WinRT・SteamVR の DLL を読み込まない | self（vr_capture） |
| F-V2 | メニュー「VR（SteamVR）に表示」・`--vr`・`VrOverlay=1` で、F-V1 のテクスチャを SteamVR のオーバーレイ（`IVROverlay`、アプリ種別 Overlay）として目の前（`VrDistance` cm 先、幅 `VrWidth` cm、向きは頭の左右の向きだけ）に表示する。不透明度は窓の不透明度に合わせる（20% 未満にはしない）。「VR：目の前に移動」で置き直す。`VrAttach`（1 左手・2 右手）では、そのコントローラーの上に腕時計のように顔へ傾けて付け、幅は `VrHandWidth` cm（コントローラーが無い間は目の前に置き、つながったら手に移る）。メニューと `--vr` は SteamVR が動いていなければ起動し、起動できなければ理由を表示して何もしない（よくある理由はすること付きの日本語で：ヘッドセットが見つからない・SteamVR がない／壊れている・起動や更新の途中・SteamVR が古い・起動できない。SteamVR の英語の理由と番号を括弧で添える）。`VrOverlay=1` での起動は SteamVR を起動せず、動いていれば表示し、なければ起動を待つ（メニューは「（SteamVR の起動待ち）」付きでチェック）。SteamVR が終了したら VR 表示を止め、VR がオンのままなら SteamVR が次に起動したとき（落ちた・再起動したときも）自動で表示し直す。終了中の SteamVR にはつなぎ直さない（つなぐと終了を妨げる） | self（vr_wait：SteamVR なしで待ち状態に入り、オフで抜ける）＋手動（SteamVR の実機） |
| F-V3 | VR 表示中は、SteamVR のダッシュボードに「Float」のタブ（Float のアイコン付き）を出し、F-V1 の同じテクスチャを映す。そのタブと、ダッシュボードを開いている間の目の前のオーバーレイを、コントローラーのレーザーで操作できる：指す＝マウス移動、トリガー＝左クリック、スティック＝ホイール（1 段 100 CSS px）。ページには信頼されたマウス操作（`isTrusted`）として届く。トリガーには遊びがある：引いた点から窓の上で「遊び」（約 1°（窓までの距離から換算）、少なくとも 1 cm を CSS px にしたもの。ダッシュボードのタブは 2 m 先の幅 2 m として）を超えて動くまでは、ポインターを引いた点に止めてページに何も送らない。超えずに離せば引いた点でクリック（押す・離す）、超えたら引いた点で押してからドラッグとして送る（シークバー・範囲選択）。引いてから 150 ms の間の動き（引くときの手の揺れ）ではドラッグにしない。遊びを超えずに 0.6 秒引き続けたら（長押し）、引いた点で右クリック（右ボタンを押す・離す。左ボタンは送らない）をして、離しても何も送らない（ページの右クリックメニュー、例：Discord のメッセージやチャンネルのメニュー）。VR からの右クリックでは Float のメニューも標準のメニューも出さない（PC の画面に出て VR からは見えないため）。レーザーが外れたら、ドラッグ中ならそこで離し、まだクリックかドラッグか決まっていなければ何も送らない | self（vr_input：疑似のレーザー操作、vr_click_slop：揺れてもクリック・引いた直後の揺れ・ドラッグ、vr_long_press_right_click：長押しで右クリック・Float のメニューを出さない）＋手動（SteamVR の実機） |
| F-V4 | ダッシュボードの「Float」タブでは、ページの下に操作バー（目の前へ・左手へ／右手へ／空間へ・小さく・大きく・戻る・検索・VR終了）を出す。目の前へ＝空間の目の前に置き直す（手に付けていたら外す。つかんで動かした場所も忘れる）、左手へ→右手へ→空間へ＝`VrAttach` を順に切り替える（ボタンの名前は次の行き先）、小さく／大きく＝今の置き場所の幅（`VrWidth` 20〜400 cm、手では `VrHandWidth` 5〜100 cm）を 0.8／1.25 倍（置き場所と幅は終了時に保存）、戻る＝前のページ、検索＝SteamVR のキーボードで入力してアドレスバーと同じ扱い（URL なら開き、それ以外は `SearchUrl` で検索）、VR終了＝メニューの「VR（SteamVR）に表示」を外すのと同じ。ページの 1 行の入力欄・複数行の入力欄・編集できる要素をレーザーでクリックすると SteamVR のキーボードを開き（パスワード欄・読み取り専用は除く）、確定した文字で欄の中身を置き換える（1 行の欄ではそのあと Enter）。PC のマウスでのクリックではキーボードを開かない | self（vr_keyboard：疑似のレーザーで欄をクリック → キーボードの確定 → フォームの送信）＋手動（SteamVR の実機） |
| F-V5 | レーザーが出ている間（ダッシュボードを開いている間と、ゲームの中で窓を指している間（F-V6））、窓の下に操作バーを出す（空間でも手でも。窓と同じ幅、36 cm〜1.2 m）。左は**つかむ所**（「つかんで移動」、手では「つかんで外す」）、右にボタン「目の前へ」「左手へ／右手へ／空間へ」「戻る」「検索」（F-V4 と同じ働き。ボタンはトリガーを離したときに働く。検索のキーボードは窓のそばに出す）。つかむ所をレーザーで指してトリガーを引いている間、窓はそのコントローラーに付いて動く（手を動かす・ひねると、その分だけ窓も動く）。手に付けていた窓は、手から外れて空間に移る（手での幅のまま）。そのままスティックを前後に倒すと、レーザーの先のまま遠く／近くへ（1 段 1.15 倍、0.3〜10 m）。トリガーを離す・レーザーが外れる・ダッシュボードを閉じる（ゲームの中ではレーザーが消える）と、その場所で、頭の方を向き水平（傾きなし）に置き直し、`VrPlace` に覚える。次の起動や SteamVR の再接続でもそこに出す。つかまずにバーの上でスティックを倒すと、今の置き場所の幅が 1.1 倍ずつ変わる（`VrWidth` 20〜400 cm、手では `VrHandWidth` 5〜100 cm） | vr（つかむ・動かす・ひねる・押す／引く・頭の方へ向け直す・`VrPlace` の読み書き）＋手動（SteamVR の実機） |
| F-V6 | ゲームの中で（ダッシュボードを閉じている間）、左右どちらかのコントローラーの先（SteamVR のレーザーが出る所、コントローラーのモデルの `tip`）から前に伸ばした線が Float の窓に当たる（縁から 2 cm 以内）状態が 150 ms 続いたら、窓に `VROverlayFlags_MakeOverlaysInteractiveIfVisible` を付けて SteamVR のレーザーを出す。レーザーが出ている間は、ダッシュボードと同じ操作（指す・クリック・スクロール・入力欄でキーボード）ができ、窓の下に操作バー（F-V5）も出る。その間、ゲームにはコントローラーの入力が届かない。線が窓と操作バーから外れ（縁から 10 cm）、SteamVR のレーザーも離れ、トリガー・つかむ・キーボードを使っていない状態が 400 ms 続いたら、フラグを外してゲームに入力を返す。窓を付けている手のコントローラーでは判定しない。ダッシュボードを開くと外す。`VrInGame=0` で使わない | vr（線と窓の当たり、出し入れの判定）＋手動（SteamVR の実機） |
| F-V7 | 窓がヘッドセットの視野の外にある間（ダッシュボードの「Float」タブを開いていないとき）は、F-V1 のテクスチャへのコピーと SteamVR への送信をしない。視野は、SteamVR が返すヘッドセットの表示範囲（両目の投影とディスプレイの傾き）に 15° の余裕を足した円錐で、窓を囲む球が少しでも入れば視野の中とする。ヘッドセットや窓を付けたコントローラーの位置が取れないときも視野の中とする。取り込みは最新のコマを 1 枚だけ持っておき、視野に戻ったら次のコマを待たずにそれを出す（大きさの変わったコマは視野の外でもコピーする）。ページと音の再生は止めない | vr（視野の判定）＋self（vr_out_of_sight：視野の外の間はコピーせず、戻ったらすぐ持っていたコマを出す）＋手動（SteamVR の実機） |
| F-V8 | 手に付けた窓（`VrAttach` 1・2）は、腕時計を見るときのように手首を顔へ向けて見たときだけ出す（`VrGlance=1`、既定）。窓の表が頭の方へ 45° 以内に向き、窓の中心が視線から 30° 以内で、頭から 80 cm 以内の状態が 150 ms 続いたら出し、表の向きが 65°・視線から 50°・1 m を超えた状態が 400 ms 続いたら隠す。レーザー・トリガー・SteamVR のキーボードを使っている間は隠さない。ダッシュボードを開いている間と、空間に置いた窓はいつも出す。隠している間は、レーザー（F-V6）・操作バー（F-V5）を出さず、テクスチャも更新しない（F-V7）。ヘッドセットやその手のコントローラーの位置が取れない間は、そのときの状態のまま | vr（手首を見ているかの判定）＋手動（SteamVR の実機） |
| F-V9 | 日本語入力：SteamVR のキーボードで確定した文字が、すべてローマ字（Microsoft IME の綴り：小文字・数字・`-`・`'`・空白だけで、子音が余らない）か、ひらがななら、語（空白で区切った単位）ごとにひらがなにし、Windows の日本語 IME（`Windows.Data.Text.TextConversionGenerator`、言語 `ja`）で変換する（1 語に 2 秒まで）。入力欄なら一番目の候補を欄に入れ（Enter は押さない）、操作バーのボタンの所に候補を最大 5 つ並べる：1 語なら IME の候補、複数語なら語ごとの一番目をつないだもの、続いてひらがな・カタカナ、最後にいつも打ったままの文字。候補を選ぶと欄の文字をそれにして（1 行の欄なら Enter）、検索ボタンからの入力ならそれで検索する。候補は選ぶまで、またはキーボードを開き直すか 30 秒で消える。候補が出ている間は操作バーを出したままにする（指せばレーザーが出る）。日本語 IME がない・変換できないとき、ローマ字でない文字（大文字・記号・URL・英語の綴り）、`VrJapanese=0` のときは、今まで通り打ったまま入れる | kana（ローマ字→ひらがな）＋self（vr_kanji：IME に聞けるか。CI の Windows では「ねこ」→「猫・ネコ・ねこ」。日本語のない Windows もあるので記録だけ）＋手動（SteamVR の実機） |
| F-V10 | VR 表示中、メニューの「VR：負荷を計測（40 秒）」で、Float がゲームに足している負荷を測る。VR の中に始まりのカードを 3 秒出し、そのあと 10 秒ずつ「出す（いつもの状態）」「隠す（オーバーレイを出さず、取り込みもページの描画も止める。音は続く）」「出す」「隠す」と切り替える。各 10 秒の初めの 2 秒は落ち着くのを待って数えず、残りの間、SteamVR が測ったフレームごとの時間（ゲームの GPU 時間・合成の GPU 時間・全体の GPU 時間・取りこぼし・再投影）と、1 秒ごとに Float のプロセス群（Float と WebView2 の全プロセス）の GPU 使用率（3D・コピー・動画デコード・その他）と GPU のメモリ（専用・共有）を、Windows のパフォーマンス カウンターから読む。終わったら Float.ini と同じフォルダーに `vr-bench-<日時>.json`（Discord の窓では `vr-bench-discord-<日時>.json`）を書き、出したときと隠したときの差（ゲームの GPU 時間・合成の GPU 時間の中央値、Float の VRAM）を VR の中のカードに 20 秒出す。途中で VR を止める・SteamVR が終わると、何も書かずにやめる。カウンターや SteamVR の時間が取れないときは、取れたものだけを書く | vrbench（中央値・95 パーセンタイル・重複の除き方・カウンター名の読み方・差の書き方）＋self（gpu_counters：カウンターを読めるか、記録だけ）＋手動（SteamVR の実機） |

### 2.6 Discord の窓

Discord 公式のウェブ版（discord.com）を、Float の 2 つ目の窓で読み書きする。Float はログインの代行・トークンの読み取り・アプリのコードの書き換えをしない（非公式のクライアントや改造したクライアントは Discord の規約に反する）。軽さは外側からだけ：分けたプロフィール、計測の通信を止める、動きを減らす、見ていない間のメモリ。

| ID | 要件 | 検証 |
|---|---|---|
| F-D1 | `Float.exe --discord`、またはメニュー「Discord を開く（別の窓）」で Discord の窓を開く（既に開いていれば前に出す。Discord の窓は 1 つだけ）。前回の Discord のページ（チャンネル）、なければ `https://discord.com/channels/@me` を開く。窓の位置・大きさ・最前面・不透明度・縦横比の固定・最後のページ・VR の表示と置き場所・幅は `[Discord]` に、それ以外の設定は `[Float]` を使う。Discord の窓のメニューの「動画の窓を開く」で動画の窓を開く（前に出す） | self（Discord の窓：discord_profile）＋手動 |
| F-D2 | Discord の窓は Discord（`discord.com`・`ptb.` `canary.discord.com`・`discord.gg`・`discordapp.com`）だけを開く。それ以外のページ（メッセージのリンク・添付ファイルをブラウザーで開く・ヘルプ）は開かずに動画の窓へ送る（`WM_COPYDATA`。動画の窓がなければ新しく開く） | discord（tests/discord）＋self（discord_link_handoff・discord_handoff） |
| F-D3 | Discord の窓は WebView2 のプロフィール「Discord」を使う（ログインと保存データが動画の窓と別、追跡防止は「バランス」）。ブラウザーのプロセスは動画の窓と共有する（起動引数は 2 つの窓でいつも同じ：5 章）。どちらを先に開いても、片方だけ VR でも、両方開ける。引数が食い違って開けないとき（Float.ini を片方の窓を開いたまま変えた）は、両方を閉じて開き直すよう案内する | self（discord_profile、discord_shared_browser：Discord の窓（VR オフ）を開いたまま、同じデータフォルダーで動画の窓（VR オン）を開く） |
| F-D4 | `BlockAds=1` なら、Discord の利用状況の計測（`/api/v*/science`）・クライアントの計測値（`/api/v*/metrics`）・エラー報告（`/error-reporting-proxy/`）を Float が空の応答（204）で返す。ページには「動きを減らす」（`prefers-reduced-motion: reduce`）を伝える（Discord は既定でこれに従ってアニメーションを減らす） | self（discord_telemetry_blocked：discord.com を開けたときだけ必須、discord_reduced_motion） |
| F-D5 | VR では、Discord の窓は別のオーバーレイ（キー `float.discord.*`、ダッシュボードのタブ「Discord」）として出し、既定で左手に付ける（`[Discord] VrAttach=1`、幅 26 cm、手首を見ると出る：F-V8）。メッセージ欄（編集できる `role=textbox`）をレーザーでクリックすると SteamVR のキーボードが開き、確定すると Enter で送る（日本語入力 F-V9 も使える）。操作バーの「検索」は「移動」になり、Discord のクイックスイッチャー（Ctrl+K）にキーボードの文字を入れてチャンネル・DM・サーバーへ移る | self（discord_chat_enter）＋手動（SteamVR の実機） |
| F-D6 | Discord の窓では、Discord のショートカット Ctrl+F（検索）・Ctrl+M・F11 をページへ渡す（動画フィットとミュートのショートカットにしない）。更新の確認は動画の窓だけがする | 手動 |
| F-D7 | Discord の窓は、`https://discord.com` の通知を最初から許可しておく（Discord が許可を求める帯を出さない）。ほかの Discord のページ（F-D2）が求めたときも通知だけは許可する。VR で表示中は、ページの通知（DM・メンション）を Windows の通知の代わりに VR の中に出す：頭に付いた小さなカード（幅 30 cm、目の前 65 cm の少し下、他のオーバーレイより手前）に、通知の題（送った人とチャンネル）と本文を 1 行ずつ、手に付けて手首を見ると出す窓（F-V8）なら「手首を見ると開きます」も。7 秒で消える。出ている間に手首を見て窓が出たら、その通知をクリックしたのと同じにする（Discord がその会話を開く）。空間に置いた窓・手首を見なくても出る窓では、窓が視界に入ったら消すだけ。届いたときに Discord の窓が既に視界にあれば出さない（窓に未読の印が出る）。新しい通知は前のものと入れ替える。VR で表示していないときは Windows の通知のまま | self（discord_notify_allowed・discord_notification、VR の通知の絵：discord_vr_toast）＋手動（SteamVR の実機） |

### 2.7 VR 版（FloatVR.exe、x64 のみ）

VR で使うための版。同じソースから `FLOAT_VR_EDITION` を付けて作る別の exe。`Float.exe`（PiP 版）は機能を増やさず保守する。

| ID | 要件 | 検証 |
|---|---|---|
| F-E1 | 設定とデータは Float.exe と別：`%LOCALAPPDATA%\FloatVR\FloatVR.ini` と `…\FloatVR\WebView2`（exe と同じフォルダーに `FloatVR.ini` があれば、そこと `FloatVR.data`）。窓のクラス・SteamVR のオーバーレイのキー（`floatvr.*`）・ダッシュボードのタブ名（FloatVR）も別にして、Float.exe と同時に動かせる。ログインは Float.exe と共有しない。Discord の窓は `FloatVR.exe --discord` | self（vr_edition_paths） |
| F-E2 | 起動したら VR に出す（`VrOverlay` は使わず、いつもオン）。SteamVR が動いていなければ SteamVR を起動せずに待ち（F-V2 の待ち）、窓のタイトルに「（SteamVR の起動待ち）」を出す。`--vr` では SteamVR を起動する。VR の操作バーの「VR終了」は「終了」で、FloatVR を閉じる | self（vr_edition_waiting） |
| F-E3 | VR に表示している間は、PC の窓を全部の画面の右の外に置き、タスクバーと Alt+Tab から外す（窓は隠さない：ページの描画と取り込みは続く）。SteamVR が終わる・VR から外れると、元の場所に戻す。画面の構成が変わったら外に置き直す。いつもタスクトレイにアイコンを出す：クリック＝PC の画面に出して手前に、右クリック＝メニュー。メニューの「PC の画面にも出す」で VR 表示中も PC の画面に出し（ログインなど）、もう一度で外に戻す。外にある間にメニューを使ったら、キー入力を元の窓（ゲーム）に返す。最小化していた窓は VR に出すときに元に戻す（最小化した窓は描かれない） | self（vr_edition_parked：外にあり、タスクバーと Alt+Tab から外れ、取り込みがページの変化を受け取る。vr_edition_desktop：PC の画面に出す・外に戻す・VR を止めて元の場所。vr_edition_tray：アイコン、記録だけ）＋手動（SteamVR の実機） |
| F-E4 | PiP の機能は持たない：最前面・不透明度（窓）・クリックスルー・位置（四隅）・サイズの選択・Alt+ホイールの大きさ・縦横比の固定のメニュー・全画面（窓とモニター全体）・VR のオン／オフ。メニュー・キー・ページからの要求のどれでも働かない（キーはページへ渡す）。窓は半透明（レイヤード）にしない。`Opacity` は VR のオーバーレイの不透明度だけに使う。動画フィット・ミュート・サイト・Discord・ホーム・戻る／進む・URL・設定ファイル・VR の目の前へ・負荷の計測は残す。フィット中は窓が動画の縦横比に合わせて大きさを変える（VR の絵が動画の形になる） | self（vr_edition_menu・vr_edition_no_pip） |
| F-E5 | VR に表示している間（`VrYieldGpu=1`、既定）、WebView2 の GPU プロセス（ページの描画と動画のデコード）と FloatVR 自身（取り込みのコピー）の GPU スケジューリングの優先度クラスを「通常より下」（`D3DKMT_SCHEDULINGPRIORITYCLASS_BELOW_NORMAL`）にする。GPU が混んでいるときはゲームの仕事が先に走る（動画のコマが遅れることはある）。VR から外れても戻さない（FloatVR は VR 用）。GPU のプロセスが作り直されたら数秒のうちにまた下げる | self（vr_edition_gpu_yield：取り込みだけの VR で、GPU プロセスを下げる呼び出しが成功し、FloatVR 自身が「通常より下」）＋手動（G-0 の計測で `VrYieldGpu` 0 と 1 を比べる） |
| F-E6 | SteamVR に送る絵は 1 秒に `VrMaxFps` 枚まで（既定 30、0 で上限なし）。それより速く変わる絵（60 fps の動画など）は間を飛ばす。飛ばした絵はコピーせず、最後の 1 枚だけ持っておき、次に送れる時が来たら送る（止まった絵が古いまま残らない）。大きさが変わった絵はすぐ送る | self（vr_edition_max_fps：毎フレーム色が変わるページで、2 秒間に送った数が 1 秒あたり `VrMaxFps`＋3 以下で 1 以上）＋手動（G-0 の計測の `picturesPerSecond`） |
| F-E7 | 画面の外にある間は、ページをヘッドセットに見える細かさで描く：窓の幅と頭からの距離（手に付けた窓は 40 cm）、ヘッドセットの描画の大きさと視野から要る画素を出し、`VrPixelDensity`（%、既定 100、0 で窓の大きさのまま）を掛け、PC の画面でのページの幅に対する割合（1/8 刻みで切り上げ、320 画素か 1/8 以上、1 以下）で描く。ページの CSS の幅は変えない（レイアウトは PC の画面と同じ、`devicePixelRatio` だけ下がる）。1 秒ごとに見直し、大きくするのはすぐ、小さくするのは 1/8 と 1/4 以上下回ったとき。PC の画面に出すときは元の細かさに戻し、保存する窓の大きさは PC の画面での大きさ | vr（割合の計算）＋self（vr_edition_picture：半分にすると CSS の幅は同じで devicePixelRatio と取り込みの幅が半分。vr_edition_desktop：PC の画面で元の大きさ）＋手動（G-0 の計測の `pictureScale`） |

### 2.8 更新の確認

| ID | 要件 | 検証 |
|---|---|---|
| F-U1 | `UpdateCheck` が有効なら、起動するたびに 1 回だけ（起動から 5 秒後、別スレッドで）GitHub の API（`api.github.com/repos/nbvftyujnbnm/Float/releases`）に公開済みのリリースを問い合わせる。定期的な確認・再試行はしない。送るのは `User-Agent: Float/<版>` と決まったヘッダーだけ | self（update_check） |
| F-U2 | 新しい版とするのは、この exe と同じメジャー番号（2.x = この版、1.x = 汎用版）で、この exe の元になったリリースより SemVer で新しいもの（正式版の exe にはプレリリースを出さない）。あれば、そのリリースごとに 1 回だけページ下部に 8 秒の通知を出し、その起動中はメニューの先頭に「新しいバージョン … をダウンロード...」を出す。選ぶと既定のブラウザーでリリースのページを開く。Float はダウンロードも実行もしない | spec（tests/update） |
| F-U3 | `UpdateCheck=0`、self-test・メモリ計測の実行中は問い合わせない。確認をしない間は `winhttp.dll` を読み込まない | 手動 |

### 2.9 再生専用の制限とセキュリティ

| ID | 要件 | 検証 |
|---|---|---|
| S-1 | 新しいウィンドウ要求は、ユーザーの操作による http / https のときだけ同じ窓で開く（それ以外は捨てる） | self（security_new_window_dropped, security_new_window_same） |
| S-2 | ダウンロードはすべてキャンセルする | self（security_download_cancelled） |
| S-3 | 許可する権限は自動再生だけ（カメラ・マイク・位置情報・通知・クリップボード読み取りは拒否）。例外は Discord の窓の Discord のページからの通知だけ（F-D7） | self（security_permissions、discord_notify_allowed） |
| S-4 | パスワード保存・自動入力・スワイプによる戻る／進むは無効 | self（security_settings） |
| S-5 | ジェスチャー通知は物理キーと窓上のポインターを確認する。フィットと縦横比の通知は現在の文書でホストが開始した操作と照合する | fit（gestures, iframe）, self（aspect_message） |
| S-6 | レンダラーのサンドボックスとサイト分離を無効にしない（`--single-process`・`--no-sandbox` などを既定で使わない） | spec（5 章の引数） |
| S-7 | MinGW 版の `WebView2Loader.dll` は exe と同じフォルダーからだけ読み込む | 手動 |
| S-8 | SmartScreen は WebView2 の既定設定を使用する | spec（5 章の引数） |
| S-9 | Float 自身（ページではなく exe）が外へ通信するのは F-U1 の問い合わせだけ。応答から使うのは版の番号（`[0-9A-Za-z.-]` に限る）だけで、URL・ファイル・スクリプトを受け取らない | spec（tests/update） |

## 3. 性能要件

想定機はノート PC だが、CI の Windows（4 CPU / 16 GB、**GPU なし**）で測った値を予算とする。
値は [`tests/budget.json`](../tests/budget.json) と一致していなければならない（spec が検証）。

- **必須**：超えたらプルリクエストの CI が失敗する。
- **警告**：外部サイトは内容が日々変わるので、超えても警告にとどめる。

| ID | 計測 | 予算 | 種別 |
|---|---|---|---|
| P-1 | ローカル 720p 動画・既定設定：合計 WS の中央値 | 120 MB 以下 | 必須 |
| P-2 | ローカル 720p 動画・既定設定：専有 WS の中央値 | 60 MB 以下 | 必須 |
| P-3 | ローカル 720p 動画・既定設定：プロセス数 | 6 個以下 | 必須 |
| P-4 | ローカル 720p 動画・既定設定：コマ落ち | 1% 以下 | 必須 |
| P-5 | ニコニコ動画 sm9・既定設定：合計 WS の中央値 | 300 MB 以下 | 警告 |
| P-6 | ニコニコ動画 sm9・既定設定：専有 WS の中央値 | 200 MB 以下 | 警告 |
| P-7 | YouTube 視聴ページ・既定設定：合計 WS の中央値 | 250 MB 以下 | 警告 |
| P-8 | `Float.exe`（MSVC、MinSizeRel）のサイズ | 1,024 KB 以下 | 警告 |

軽さは実行中のメモリと CPU（P-1〜P-7、VR ではゲームへの負荷）で判断する。exe のサイズは目安で、
大きなライブラリを取り込むなどの思わぬ肥大だけを警告で知らせる（数 KB の増減のためにコードを曲げない）。

計測方法：設定ごとに空のプロファイルで起動し、動画ページを開いてフィットし、
10 秒後から 1 秒おきに 30 回、Float が起動した全プロセス（ホスト、WebView2 のブラウザ・
レンダラー・GPU・ユーティリティ・クラッシュ報告）を測る。
合計 WS は各プロセスのワーキングセットの合計、専有 WS はタスクマネージャーの「メモリ」列と同じ数え方。
ローカル動画では実際の再生と 30 サンプルの取得を必須とする。既定設定の試行は製品と同じ既定値を使う。

## 4. 設定（Float.ini）

`%LOCALAPPDATA%\Float\Float.ini`（UTF-16、BOM 付き。空のファイルを置いたときも BOM を書いてから使う：self（ini_bom_for_empty_file））。exe と同じフォルダーに置くとポータブルモード。
既定値は `src/config.cpp` と `src/app.h` の `Config` と一致していなければならない（spec が検証）。

Discord の窓（F-D1）は、`X`・`Y`・`Width`・`Height`・`Topmost`・`Opacity`・`AspectLock`・`LastUrl`・`VrOverlay`・`VrWidth`・`VrDistance`・`VrAttach`・`VrHandWidth`・`VrPlace` を `[Discord]` から読み書きする。既定値は下の表と同じだが、`AspectLock` は 0、`VrAttach` は 1（左手）、`VrHandWidth` は 26。ほかのキーは `[Float]` のものを使う。

| キー | 既定値 | 範囲・内容 |
|---|---|---|
| `Topmost` | 1 | 最前面に固定 |
| `Opacity` | 100 | 20〜100（%） |
| `AspectLock` | 1 | 縦横比を固定 |
| `FrameWidth` | 4 | 0〜16（DIP） |
| `RestoreLastUrl` | 1 | 前回のページを開いて起動 |
| `FullscreenToMonitor` | 0 | サイトの全画面をモニター全体にする |
| `DevTools` | 0 | F12 で DevTools |
| `MemorySaver` | 1 | 補助プロセスをまとめる起動引数（5 章）を使う |
| `TrimInFit` | 1 | フィットから 5 秒後に WebView2 のメモリ目標を LOW にする。フィット対象が切り替わったときも 5 秒後に再適用する |
| `TrimAfterLoad` | 1 | ページの読み込み（YouTube 内の画面遷移を含む）から 10 秒後に、Float と WebView2 のプロセスのワーキングセットを解放する |
| `TrimInBackground` | 1 | 別の窓が 15 秒以上アクティブなら、最小化中と同じく WebView2 のメモリ目標を LOW にし、補助プロセスのワーキングセットを解放する。Float がアクティブになったら NORMAL に戻す |
| `ThrottleInFit` | 1 | フィット中は、動画を表示している文書の `requestAnimationFrame` を 1 秒に 1 回にまとめる（隠れたコメント層・UI・広告の描画を止める） |
| `YouTubePlayer` | 1 | YouTube の動画をプレイヤーページで開く（F-Y1〜3） |
| `YouTubeHome` | 1 | YouTube のホームと検索を Float の軽量ページで開く（F-Y6） |
| `YouTubeClean` | 1 | YouTube のページから広告枠・宣伝・Shorts の棚とサムネイルのプレビュー再生をなくす（F-Y4） |
| `BlockAds` | 1 | 広告と追跡の通信に空の応答を返す（F-Y5） |
| `UpdateCheck` | 1 | 起動時に 1 回、新しい版を確認する（F-U1） |
| `UpdateNotified` | （空） | 通知を出した最新の版（自動で保存。同じ版の通知は 1 回だけ） |
| `HardwareDecodeOnly` | 1 | GPU でデコードできない VP9 / AV1 をページに「非対応」と答える |
| `StrictTracking` | 1 | トラッキング防止を「厳格」にする |
| `BufferAhead` | 30 | 動画に対応付けられた MSE バッファの先読み上限（秒）。0 で無制限、最大 3600 |
| `MediaBufferMB` | 64 | MSE バッファ 1 本が持てる映像の量（MB）。超えると再生済みの部分から捨てる。音声はその 1/8（最小 2）。0 で Chromium の既定（映像 150 MB、音声 12 MB）、最大 1024 |
| `MaxVideoHeight` | 720 | ページに「再生できる」と答える動画の高さの上限（縦長の動画は短い辺）。YouTube では超えた画質をプレイヤーの画質設定でも抑える。0 で無制限、最大 4320 |
| `VrOverlay` | 0 | 起動時に SteamVR のオーバーレイに表示する。SteamVR が動いていなければ起動を待つ（F-V2）。メニューで切り替えると保存される |
| `VrWidth` | 80 | VR に表示する幅（cm、10〜1000）。VR の操作バーの「小さく」「大きく」でも変わり、終了時に保存される |
| `VrDistance` | 150 | 目の前に置くときの距離（cm、30〜1000） |
| `VrAttach` | 0 | VR の置き場所：0 空間（目の前）、1 左手、2 右手。VR の操作バーで切り替えると終了時に保存される |
| `VrHandWidth` | 24 | 手に付けたときの幅（cm、5〜100）。操作バーの「小さく」「大きく」でも変わる |
| `VrPlace` | （空） | 空間で、操作バーでつかんで動かした置き場所（SteamVR の立った姿勢の空間での 3×4 行列、12 個の数）。空なら目の前に置く。つかんで動かすと終了時に保存され、「目の前へ」で空に戻る。行列が回転でない・部屋の中心から 20 m より遠いときは使わない（F-V5） |
| `VrInGame` | 1 | ゲームの中でも、コントローラーで Float を指すとレーザーが出て操作できる（F-V6）。0 でダッシュボードを開いている間だけ |
| `VrGlance` | 1 | 手に付けた窓は、手首を顔へ向けて見たときだけ出す（F-V8）。0 でいつも出す |
| `VrJapanese` | 1 | SteamVR のキーボードで打ったローマ字を、Windows の日本語 IME で漢字かな交じりに変換して候補を出す（F-V9）。0 で打ったまま |
| `VrYieldGpu` | 1 | FloatVR.exe だけ：VR に表示している間、WebView2 の GPU プロセスと FloatVR 自身の GPU のスケジューリングの優先度を「通常より下」にし、GPU が混んでいるときはゲームの描画を先にする（F-E5）。0 で通常のまま |
| `VrPixelDensity` | 100 | FloatVR.exe だけ：VR に表示している間、ページをヘッドセットの画素密度の何 % の細かさで描くか（F-E7）。0〜400、0 で窓の大きさのまま。文字をもっとくっきりさせたいときは 150 など |
| `VrMaxFps` | 30 | FloatVR.exe だけ：SteamVR に送る絵の 1 秒あたりの上限（F-E6）。0〜240、0 で上限なし（変わるたびに送る）。動画をなめらかにしたいときは 60 |
| `StartPage` | youtube | スタートページ：`youtube` は YouTube の軽量ページ（F-Y6）、`sites` は `[Sites]` のサイト一覧（F-N3）。メニューの「サイト」→「サイト一覧をホームにする」でも切り替わり、終了時に保存される |
| `HomeUrl` | （空） | 空ならスタートページ |
| `SearchUrl` | YouTube 検索 | `%s` が検索語 |
| `BrowserArguments` | （空） | 追加の Chromium 引数。`--enable-features` / `--disable-features` は既定と合成し、同じ機能は後の指定が優先 |
| `[Sites]` | YouTube ほか 6 件 | `名前=URL` |

## 5. WebView2 の起動引数

`src/browser.cpp` と一致していなければならない（spec が検証）。

常に：

```
--autoplay-policy=no-user-gesture-required
--disable-features=msWebOOUI,msPdfOOUI
```

`MemorySaver=1`（既定）のとき追加：

```
--js-flags=--optimize-for-size
--enable-features=NetworkServiceInProcess2
--disable-features=AudioServiceOutOfProcess,BackForwardCache,SpareRendererForSitePerProcess
```

x64 版（VR 対応）ではいつも追加（窓が他の窓に隠れても WebView2 が描画をやめないように。VR をあとからメニューで有効にしてもすぐ効き、
動画の窓と Discord の窓が VR の設定に関係なく同じ引数でブラウザーのプロセスを共有できる）。ARM64 版では付けない：

```
--disable-features=CalculateNativeWinOcclusion
```

`MediaBufferMB` が 0 でなければ追加（既定 64 のとき）：
`--mse-video-buffer-size-limit-mb=64 --mse-audio-buffer-size-limit-mb=8`
（音声は 1/8、16 未満では 2）。

## 6. 既知の制約

- DRM 保護されたサイトが再生できるかは WebView2 ランタイム次第（未検証）。
- 閉じた Shadow DOM の中の動画は検出できない。
- 広告ブロックは持たない（厳格なトラッキング防止で広告・計測用フレームの多くは読み込まれない）。
- VR 表示は SteamVR（OpenVR）だけに対応する。Oculus ランタイムや Virtual Desktop（VDXR）だけで動かしているときは表示されない。
  窓を最小化すると VR 側の更新も止まる（キャプチャは表示中の窓だけを取る）。CI には SteamVR がないので、オーバーレイは実機で確認する。
- x64 版は VR を使わないときも、他の窓に完全に隠れた窓の描画を止めない（5 章。既定の最前面なら隠れない。最小化すれば止まる）。
- CI には GPU がない。YouTube は CI に動画を配信せず、Vimeo は CI を遮断するので、
  これらの再生時の値は実機で測る必要がある。
- Discord の窓（2.6）は音声通話・画面共有・ファイルのダウンロードに対応しない（読み書きと DM だけ）。
  動画の窓と同じブラウザーのプロセスを使うので、5 章の引数は 2 つの窓で同じでなければならない（VR の設定には左右されない）。
  片方の窓を開いたまま `MemorySaver`・`MediaBufferMB`・`BrowserArgs` を変えると、もう片方は開けない（そう案内する）ので、両方を閉じてから開き直す。
  CI には Discord のアカウントがないので、ログイン後の画面（チャンネル・DM・通知）は実機で確認する。

## 7. プルリクエストの検証

プルリクエストごとに GitHub Actions が次を実行する。

| ジョブ | 内容 | 失敗の条件 |
|---|---|---|
| Spec consistency | 3〜5 章の表とコード・予算ファイルの突き合わせ。**文書だけの変更でも実行する** | 不一致 |
| MSVC x64 / ARM64 | ビルドと exe サイズ（P-8、超えたら警告だけ） | ビルド失敗 |
| MinGW-w64 cross build | Linux からのクロスビルド | ビルド失敗 |
| Video-fit script | 2 章の fit 検証 | テスト失敗 |
| Self-test | Windows 実機の WebView2 で 2 章の self 検証 | テスト失敗 |
| Playback memory benchmark | 3 章の計測。結果表と予算の判定をジョブのサマリーに出す。計測機能付きの開発版（`float-dev-x64`）を作り、Windows PowerShell 5.1 で動くことを確かめる | ローカル動画の再生・採取失敗、必須予算の超過、開発版の計測の失敗 |

レビューでは加えて次を確認する（プルリクエストのテンプレートにチェック欄がある）。

- 変更が 1 章の優先順位（軽さが最優先）に沿っているか。メモリ・CPU が増える変更は理由と計測値があるか。
- 手動検証の項目に触れる変更なら、Windows で動作を確かめたか。
- 仕様が変わるなら、この文書を同じプルリクエストで更新したか。
