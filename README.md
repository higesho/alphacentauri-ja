# シド・マイヤーズ アルファ・ケンタウリ 日本語化MOD

GOG.com 版「Sid Meier's Alpha Centauri Planetary Pack」を日本語で遊べるようにする、非公式のファンメイドMODです。
本編「Alpha Centauri」と拡張版「Alien Crossfire」の両方に対応しています。
開発元・販売元とは関係ありません。

- サイト（紹介・入れ方）: https://higesho.github.io/alphacentauri-ja/
- ダウンロード: [リリース](https://github.com/higesho/alphacentauri-ja/releases/latest) の `AlphaCentauri_JP.zip`
- 日本語化プロジェクトの一覧: https://higesho.github.io/ja/

## 入れ方

1. `AlphaCentauri_JP.zip` の中の `winmm.dll` を、ゲームのフォルダ（`terranx.exe` と `terran.exe` があるフォルダ）に置きます。
2. いつもどおり GOG Galaxy やショートカットから「Sid Meier's Alpha Centauri」か「Sid Meier's Alien Crossfire」を起動します。

最初に起動したとき、日本語の文章を `%LOCALAPPDATA%\SMACJP` に用意します。ゲームのファイルは書き換えません。

外すときは、ゲームのフォルダの `winmm.dll` を消せば英語版に戻ります（`%LOCALAPPDATA%\SMACJP` も消してかまいません）。
配布物には原作のプログラムやデータは入っていません。

## ご意見・誤訳の報告

誤訳や不自然な訳に気づいたら、Issues で教えてください。

## クレジット・権利

- 日本語の表示には Windows の MS ゴシックを使っています。
- ゲームの画像・文章の権利は原作の権利者にあります。
- `src/` の自作のプログラムは MIT ライセンスです（[LICENSE](LICENSE)）。
