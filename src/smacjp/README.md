# アルファ・ケンタウリ 日本語化 ソース

GOG 版 Sid Meier's Alpha Centauri Planetary Pack 用の `winmm.dll`（ゲームのフォルダに置くと、文章を日本語にして描く）と、訳から配布用のデータを作る道具です。

- `dll/` … winmm.dll の本体。`tools/build.py --patch` で作った `dll/patch.bin`（元の txt に当てる訳の差分）を資源として埋め込み、`build.bat`（Visual Studio の x86 の cl）で組み立てます。`build.bat test` は試験用の仕組み（`SMACJP_TEST`）を入れた版を作ります（配布しません）
- `tools/extract.py` … ゲームの txt から英文を抜き出す
- `tools/mk_batches.py` … 英文を組に分け、用語集の語を添える
- `tools/check_ja.py` … 訳を検査する（変数・記号・長さ・文字コード）
- `tools/build.py` … 訳から日本語の txt（EUC-JP）と `dll/patch.bin` を作る
- `tools/sc_tr.py` … シナリオ（.SC）の中の勢力・基地・ユニット・地名を日本語にする（`build.py` から呼ぶ）
- `tools/make_dist.py` … 配布用の zip を作る
- `tools/mk_testgame.py` / `tools/win.py` … 試験用のゲーム一式を作り、窓のまま動かして撮影・操作する

必要なもの: Python 3（Pillow）、Visual Studio。
ゲーム本体（GOG 版）と訳のファイルは各自で用意してください。
