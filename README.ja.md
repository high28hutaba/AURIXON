# AURIXON

[English](README.md) · [ダウンロード](https://github.com/high28hutaba/AURIXON/releases)

AURIXONはFutaba / HIGH28によるオープンソースのウェーブテーブル・シンセサイザーです。スペクトル変形を備えた原版に、組み替え可能なVOICEラック、演奏用モジュール、独自のライブラリーとテーマを追加しています。

![AURIXONのVOICEラックとモジュレーション画面](docs/images/aurixon-voice.png)

## 原版からの主な変更

| 項目 | AURIXON |
| --- | --- |
| VOICEラック | OSCを最大5個、サンプラーとSoundFontをそれぞれ5個、ボイスフィルターを4個まで追加できます。音源の出力先やフィルターの直列ルーティングを設定できます。 |
| 演奏 | SCALE、CHORD、ARPを必要に応じて追加できます。画面下の鍵盤で演奏中と生成された音を確認でき、SCALEの対象外のキーは非表示になります。 |
| 音作り | エフェクトラックの並べ替え、マトリックスの割り当て、RAND AMPの倍音パターンの切り替えと保存に対応しています。 |
| ライブラリー | AURIXONとLEGACYを切り替えられます。プリセットとウェーブテーブルは、現在の検索結果からサイコロで選べます。 |
| テーマ | AdvancedのSkinに10種類のテーマを同梱しています。旧形式のコンテンツも対応形式から開けます。 |

## 4.0の変更点

3.xの画面とDAW接続を保ち、発音・エフェクト処理の一部をRustに移しました。エフェクトラックから **Limiter**、**Granular**、**Reverse Reverb**、**Allpass Phase** を追加できます。SoundFontブラウザーではプログラム名も検索できます。

[互換性とCPU負荷の測定結果（英語）](docs/4.0-validation.md)

### 対応環境

| OS | 配布形式 | 初期ライブラリーの場所 |
| --- | --- | --- |
| Windows x64 | VST3、スタンドアロン | ドキュメント内の `AURIXON` |
| [macOS Universal](README-macOS.md) | AU、VST3、スタンドアロン | `~/Music/AURIXON` |
| Linux x86_64 | VST3、スタンドアロン | `$XDG_DATA_HOME/aurixon` または `~/.local/share/aurixon` |

Linuxでは展開した `AURIXON.vst3` フォルダーを `~/.vst3/` に置き、DAWで再スキャンしてください。Mac版はアドホック署名で、Appleの公証は受けていません。移行前に既存プロジェクトのコピーを保存してください。

## Windows版

Windows x64用セットアップにVST3とスタンドアロンを収録しています。プリセットメニューの **Check for Updates** でGitHub Releasesを確認できます。ダウンロードを選ぶと、ファイルの検証後に **Open installer** が表示されます。セットアップ画面で **Install** を押す前に、作業を保存し、DAWやスタンドアロンを終了してください。アプリ内から更新した場合、プリセットと設定は保持されます。セットアップを直接起動した場合も既存のユーザーデータを保持します。LEGACYライブラリーは独立したフォルダーにあります。

Windows版のビルドについては [ビルド手順](docs/build-windows.md) を参照してください。

## Factoryライブラリー

セットアップはプリセット、ウェーブテーブル、LFOシェイプ、サンプルを `Documents/AURIXON/Factory` に配置します。更新チェックが有効な場合、起動時にGitHubの一覧と照合します。不足や差分があれば **Restore Factory content** から復元できます。この方法ではFactoryを置き換え、Userフォルダーを保持します。

プリセットブラウザーで項目を中クリックすると、編集中の音色を切り替えずにC4を1秒間試聴できます。サンプラーの **POSITION** を0%にしてLFOを割り当て、ユニポーラで割り当て量を100%にすると、LFOの上りで先頭から末尾へ、下りで末尾から先頭へ再生します。波形には現在位置を表示します。照準アイコンはルート音の自動調律、波形アイコンはピッチを検出できる素材のフォルマント維持です。

## コミュニティとサポート

使い方の質問、不具合の報告、ご意見は [AURIXONのDiscordサーバー](https://discord.gg/PhpnzSR3Ye) へどうぞ。

## ライセンスとクレジット

Matt Tytelと貢献者による[原版のシンセサイザー](https://github.com/mtytel/vital)を改変したものです。原版の著作権表示とライセンス通知を保持しています。[GNU General Public License バージョン3以降](LICENSE)で配布します。依存ライブラリーの通知は各ソースに含まれています。

## スター履歴

[![AURIXONのGitHubスター履歴](https://api.star-history.com/svg?repos=high28hutaba/AURIXON&type=Date)](https://www.star-history.com/#high28hutaba/AURIXON&Date)
