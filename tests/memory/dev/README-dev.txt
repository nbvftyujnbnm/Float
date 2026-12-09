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
    tests\memory\run.ps1      計測スクリプト（CI と同じもの）
    tests\memory\media.html   ローカル動画のページ
    tests\memory\media.webm   テスト動画（VP9 + Opus、1280x720、60 秒）
    tests\budget.json         仕様の性能予算（docs/SPEC.md 3 章）
