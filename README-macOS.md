# AURIXON for macOS

This Universal build includes the standalone app, VST3, and AUv2 for Intel and Apple Silicon.

| Format | Where to put the item |
| --- | --- |
| `AURIXON.app` | `/Applications` |
| `AURIXON.vst3` | `~/Library/Audio/Plug-Ins/VST3` |
| `AURIXON.component` | `~/Library/Audio/Plug-Ins/Components` |

Quit your DAW before installing a plug-in. Reopen it and rescan for instruments in its plug-in manager. Choose VST3 in Cubase or FL Studio, or AU in an AU host such as Logic Pro or GarageBand.

## macOS security notice

This ZIP contains ad hoc-signed builds for testing. Apple Developer ID signing and notarization are needed for distribution under the standard Gatekeeper policy. A downloaded copy may be blocked by macOS or by the DAW during scanning. If that happens, use an Apple-notarized build when it becomes available. [Apple's guide to Gatekeeper and downloaded software](https://support.apple.com/en-us/102445)

## Factory content and feedback

Factory and User content live under `~/Music/AURIXON` by default. **Check for Updates** can offer to restore Factory content from GitHub. Keep the DAW open while the restore runs. For a scan or restore failure, include your macOS and DAW versions, whether you loaded AU or VST3, and the exact message. A crash report from Console also helps.

## 日本語

IntelとApple Siliconに対応するUniversalビルドです。スタンドアロン、VST3、AUv2を同梱しています。

| 形式 | 配置先 |
| --- | --- |
| `AURIXON.app` | `/Applications` |
| `AURIXON.vst3` | `~/Library/Audio/Plug-Ins/VST3` |
| `AURIXON.component` | `~/Library/Audio/Plug-Ins/Components` |

DAWを終了してからプラグインを配置し、再起動後にプラグイン管理画面で再スキャンしてください。CubaseやFL StudioではVST3を、Logic ProやGarageBandなどのAU対応ホストではAUを選べます。

このZIPはアドホック署名の検証版です。標準のGatekeeper設定で配布するにはDeveloper ID署名とAppleの公証が必要です。ダウンロード後のスキャンでブロックされた場合は、公証済みビルドが用意され次第そちらを使用してください。[AppleによるGatekeeperの説明](https://support.apple.com/ja-jp/102445)

FactoryとUserの既定の保存先は `~/Music/AURIXON` です。**Check for Updates** からFactoryの復元を案内されることがあります。復元中はDAWを開いたままにしてください。問題を報告するときは、macOSとDAWのバージョン、AUかVST3か、表示されたメッセージを添えてください。クラッシュ時はConsoleのクラッシュレポートもあると調査できます。
