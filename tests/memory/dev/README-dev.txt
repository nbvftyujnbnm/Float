Float 開発版（計測機能付き）
==========================

通常の Float と同じように使えるうえ、再生中のメモリを計測する機能が入っています。
計測結果は CI（GitHub Actions、GPU なしの Windows）と同じ表で出るので、比べられます。

■ 使い方

1. zip を展開したフォルダーの bench.cmd をダブルクリックする。
2. Float の窓が何度か開いては閉じる（計 10 分ほど。その間は PC を操作しないでください）。
   計測する組み合わせ：
   - ローカルの 720p 動画（同梱の media.webm）：対策なし / Float 既定
   - YouTube：対策なし / Float 既定
   - ニコニコ動画 sm9：対策なし / Float 既定 / 先読み上限の比較
3. 終わるとメモ帳で results\results.md が開く。この内容（または results フォルダーごと）を
   共有してください。PC の構成（CPU・メモリ・GPU・DPI）も表の先頭に記録されます。

一部だけ計測する例（コマンドプロンプトで）：
    bench.cmd -Configs default

■ 再生を続けたときのメモリ（long.cmd）

1 本の動画を再生し続け、10 秒ごとにメモリを記録します。最初の 1 分（Float がメモリを
整理し終わるまで）より後にどれだけ増えたかを、プロセスの種類（画面描画・GPU・
ブラウザー本体など）ごとに表にします。Float の既定と、再生済みの動画を捨てない設定
（MediaBufferMB=0、2.0.0-beta.2 までと同じ）の 2 回を続けて測ります。

    long.cmd                    YouTube（Big Buck Bunny）を 9 分 × 2 回（約 20 分）
    long.cmd 30 "URL"           URL の動画を 30 分 × 2 回（増えるのに気づいた動画で）

終わるとメモ帳で results-long\results.md が開きます。results-long フォルダーの中の
series.csv（10 秒ごとの全記録）も一緒に共有してもらえると、原因を絞り込めます。

■ 注意

- 計測ごとに新しい空のプロファイルで起動するので、普段の Float の設定・ログイン状態には触れません。
- 「対策なし」の計測は、ニコニコ動画で 1.5 GB ほどメモリを使います。
- 通常の Float として使う場合は、この Float.exe をそのまま起動してください（計測機能は
  コマンドライン引数を付けたときだけ動きます）。
- 署名のない開発版なので、初回に SmartScreen の警告が出ることがあります
  （「詳細情報」→「実行」）。

■ 中身

    Float.exe                 計測機能付きのビルド（x64）
    bench.cmd                 計測の実行
    long.cmd                  再生を続けたときのメモリの計測
    tests\memory\run.ps1      計測スクリプト（CI と同じもの）
    tests\memory\media.html   ローカル動画のページ
    tests\memory\mse.html     同じ動画を動画サイトと同じ方式（MSE）で再生するページ
    tests\memory\media*.webm  テスト動画（VP9 + Opus、1280x720、60 秒。映像だけ・音声だけも）
    tests\budget.json         仕様の性能予算（docs/SPEC.md 3 章）
