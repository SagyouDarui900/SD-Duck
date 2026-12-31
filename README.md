# SD-Duck

[日本語](README.md) | [English](README.en.md)

DAW の再生位置同期、外部サイドチェイン音声、および MIDI ノートオンの 3 方式に対応した 64-bit VST3 ダッキングプラグインです。周波数帯域分割処理、Mid 成分のみへの適用、およびゲインリダクション波形の視覚表示機能を備えています。

- **フォーマット**: VST3 (64-bit)
- **対応 OS**: Windows 10 / Windows 11 (x64)
- **フレームワーク**: JUCE 8 (C++20)
- **バージョン**: 0.6.0
- **ライセンス**: GNU General Public License v3.0 (GPLv3)

## 主な機能

- **3 種類のトリガーモード**
  - **`Sync` (Tempo Sync)**: DAW のタイムライン位置（`ppqPosition`）から毎サンプル位相を直接算出します。BPM 変更マーカー、変拍子、ループ再生、ランダムシーク時にも位相ずれが発生せず、再生停止時はゲインを `1.0` に復帰させます。Attack + Hold + Release が周期を超える場合、リリース時間を周期内に収まる長さへ制限します。
  - **`Audio` (Sidechain)**: 外部入力（`ch 3/4`）の信号を検出し、連続追従する `Follow` モード（時定数は設定値の 0.33 倍、フル Depth 到達超過量 `6 dB`）または立ち上がりのみで動作する `One-Shot` モード（不応期 `30 ms`、ヒステリシス `-3 dB`）でダッキングを実行します。
  - **`MIDI` (MIDI Trigger)**: 入力された MIDI ノートオン信号を受信したサンプル位置でエンベロープを実行します。対象ノート番号（`Any Note` または `0〜127`）とベロシティ感度（`0〜100 %`）を設定できます。
- **周波数分割とターゲットチャンネル**
  - `Split Active` を有効にすると、4 次 Linkwitz-Riley フィルタ（`24 dB/oct`）で低域と高域を分割し、低域のみにダッキングを適用して再合成します。
  - `Target` で `Stereo` または `Mid Only`（`M = 0.5(L + R)` のみ減衰）を選択できます。
  - 未処理原音（フィルタ適用前）と処理済み音声を `Mix` でブレンドします。
- **ゼロレイテンシとノイズ防止**
  - 先読み処理を行わないため、プラグイン遅延（PDC）は `0` サンプルです。`Audio` モードで `Lookahead` を `2 ms` / `5 ms` にすると、メイン入力をその分だけ遅らせ、同じ段数を PDC としてホストへ報告します（48 kHz では `2 ms` = 96 サンプル、`5 ms` = 240 サンプル）。`Sync` / `MIDI` モードでは先読みは働かず、遅延は `0` です。
  - 算出したゲイン係数に時定数 `1.0 ms` のワンポールローパススムージングを適用し、急峻なアタックや周期リセット時のクリックノイズを防止します。
- **差分波形ビジュアライザと固定パレット UI**
  - 処理後の残存波形（Post-Duck）と減衰した差分領域を色分けして描画し、`0 dB〜-24 dB` のゲインリダクション曲線およびピークホールド付き `Max GR` 値を表示します。
  - 外部サイドチェイン波形（Kick View）を重畳表示します。フィルタ後のサイドチェインのピークを Post 波形と同じ振幅スケールで描くため、トリガーのタイミングと GR 曲線を並べて確認できます。サイドチェインが無音の期間は描画しません。
  - サイドチェイン入力の受信状態（`SC: ACTIVE` / `SC: NO SIGNAL` / `SC: READY`）をリアルタイムで表示します。
  - 再生停止かつ無音（`-80 dB` 以下）が 1 秒継続すると描画更新を休止します。
  - UI は Light / Orange 固定パレットです。配色は白背景（`#FFFFFF`）、サイドバー（`#FF9800`）、アクセント（`#FF8C00`）で、テーマ切替はありません。表示フォントは Audiowide と Share Tech Mono です。
- **A/B スロット比較**
  - ビジュアライザ右上の `A` / `B` ボタンで、2 つの設定スロットを切り替えます。クリックでスロットを切り替え、右クリックで現在のスロットをもう一方のスロットへコピーします。スロットの切り替えはホストへのオートメーション通知を行いません。
  - A/B スロットと現在のプリセット番号はプロジェクト保存に含まれます。旧形式の保存データには A/B 情報がないため、読み込み時はスロットをリセットします。
- **ファクトリープリセット 12 種**
  - ホストのプログラムメニューから選びます。`Default`、`Four-on-the-Floor`、`Short Kick`、`Slap Bass`、`Vocal Duck`、`Bass Pump`、`Pad Breathe`、`Kick & Bass Tight`、`Gentle Glue`、`MIDI Trigger`、`YTPMV Fast`、`Deep House` の 12 種です。プリセット適用は全パラメータを 1 回の操作で書き換えるため、対応するホストでは 1 回の Undo になります（REAPER での確認が必要です）。
  - `Lookahead`、`SC Listen`、`Sync Phase` はプリセットで上書きしません。プリセット適用後にパラメータを手動で変えると Custom 状態になります。
- **バイパス時の状態リセット**
  - バイパス中は音声を素通しし、ゲイン、エンベロープフォロワー、One-Shot タイマー、ビジュアライザの状態をリセットします。バイパス解除後にバイパス直前の古い減衰が残りません。`Lookahead` 有効時はバイパス信号も同じ段数だけ遅らせます。

## 用語説明

- **ダッキング (Ducking)**: ある信号（キックなど）の入力や一定リズムに合わせて、別トラック（ベースやコードなど）の音量を一時的に下げる処理です。
- **サイドチェイン (Sidechain)**: 減衰させたいトラックとは別のトラックから音声信号（`ch 3/4`）を入力し、音量制御のトリガーとして使用するルーティング手法です。
- **エンベロープフォロワー (Envelope Follower)**: 入力信号の瞬時的な振幅変化を追跡し、滑らかな音量変化曲線（エンベロープ）を抽出する処理です。
- **ヒステリシス (Hysteresis)**: トリガーがオンになる閾値とオフになる閾値に差を設け、境界付近での連続的な誤動作（チャタリング）を防ぐ仕組みです。
- **Linkwitz-Riley フィルタ**: 帯域分割後の低域と高域を再合成した際、クロスオーバー周波数付近の振幅応答が平坦になるフィルタ設計です。
- **Mid / Side (M-S) 処理**: ステレオ信号を中央定位成分（Mid）と左右広がり成分（Side）に変換し、特定の成分だけを加工する手法です。
- **A/B スロット**: 現在のパラメータ設定と、もう一方の設定を保持する 2 つの保存領域です。ボタンの切り替えで 2 つの設定を比較します。

## 操作方法

1. `Mode` でトリガー方式（`Sync` / `Audio` / `MIDI`）を選択します。
2. `Depth`、`Attack`、`Hold`、`Release`、`Curve` で減衰量と時間変化の形状を調整します。
3. 低域のみを抑制したい場合は `Split Active` を有効にし、`Split Freq` で分割周波数を設定します。

### 画面操作

| 操作 | 動作 |
| :--- | :--- |
| ドラッグ・マウスホイール | パラメータ値の変更 |
| ダブルクリック | パラメータを初期値へ戻す |
| `Alt` + クリック / `Shift` + ダブルクリック | 数値のキーボード入力 |
| `Shift` + ドラッグ | パラメータ値の微調整 |
| ビジュアライザ右上の `A` / `B` ボタンのクリック | A/B スロットの切り替え |
| ビジュアライザ右上の `A` / `B` ボタンの右クリック | 現在のスロットをもう一方のスロットへコピー（`Copy A -> B` / `Copy B -> A`） |
| ウィンドウ右下隅のドラッグ | アスペクト比（`720:560`）を保持したリサイズ |

### REAPER でのサイドチェイン設定手順（`Audio` モード）

1. トリガー元トラック（キックなど）の `ROUTE` ボタンから、適用先トラックへのセンドを追加します。
2. 送信先チャンネルを `Audio: 1/2 => 3/4` に設定します。
3. 適用先トラックに `SD-Duck` を挿入し、`Mode` を `Audio` に設定します。
4. 画面上部の状態表示が `SC: ACTIVE` になっていることを確認します（`SC Listen` を有効にするとフィルタ後のサイドチェイン信号を単体でモニターできます）。

## パラメータ一覧

すべてのパラメータは DAW のオートメーションおよびプロジェクト保存に対応しています。

| パラメータ ID | 表示名 | 範囲 / 選択肢 | 初期値 | 説明 |
| :--- | :--- | :--- | :--- | :--- |
| `mode` | Mode | `Sync` / `Audio` / `MIDI` | `Sync` | トリガー方式の選択 |
| `sync_rate` | Rate | `1/1`, `1/2`, `1/4`, `1/8`, `1/16`, `1/4T`, `1/8D` | `1/4` | `Sync` モード時の周期音価 |
| `sc_detect` | Detect Type | `Follow` / `One-Shot` | `One-Shot` | `Audio` モード時の検出方式 |
| `threshold` | Threshold | `-60.0 〜 0.0 dB` | `-18.0 dB` | `Audio` モード時の検出閾値 |
| `depth` | Depth | `0.0 〜 100.0 %` | `80.0 %` | 最大音量減衰率（`100%` で無音） |
| `attack` | Attack | `0.0 〜 100.0 ms` | `2.0 ms` | 減衰にかかる時間（中央値 `10 ms` の対数変化） |
| `hold` | Hold | `0.0 〜 500.0 ms` | `20.0 ms` | 最大減衰量を維持する時間（中央値 `50 ms` の対数変化） |
| `release` | Release | `10.0 〜 1000.0 ms` | `150.0 ms` | 原音の音量に復帰する時間（中央値 `150 ms` の対数変化） |
| `curve` | Curve | `-1.0 〜 +1.0` | `0.0` | リリースおよび Follow 検出の応答曲線（`-1.0`: 急、 `0.0`: 線形、 `+1.0`: 緩やか） |
| `split_enabled` | Split Active | `Off` / `On` | `Off` | 低域限定ダッキングの有効化 |
| `split_freq` | Split Freq | `30.0 〜 500.0 Hz` | `120.0 Hz` | 4 次 Linkwitz-Riley クロスオーバー周波数 |
| `channel_mode` | Target | `Stereo` / `Mid Only` | `Stereo` | ダッキング適用対象成分の選択 |
| `midi_note` | MIDI Note | `0 〜 128` | `0` | MIDI トリガー対象（`0`: 全ノート、`1〜128`: ノート 0〜127） |
| `midi_vel_sens` | Vel Sens | `0.0 〜 100.0 %` | `0.0 %` | MIDI ベロシティによる Depth 変調感度 |
| `sc_hpf` | SC HPF | `20.0 〜 2000.0 Hz` | `20.0 Hz` | サイドチェイン検出用ハイパスフィルタ |
| `sc_lpf` | SC LPF | `200.0 〜 20000.0 Hz` | `20000.0 Hz` | サイドチェイン検出用ローパスフィルタ（HPF + 10 Hz 以上に制限） |
| `sc_listen` | SC Listen | `Off` / `On` | `Off` | 有効時、検出用サイドチェイン信号をメイン出力へ 100% 出力 |
| `mix` | Mix | `0.0 〜 100.0 %` | `100.0 %` | 原音（Dry）と処理音（Wet）の混合比率 |
| `lookahead` | Lookahead | `Off` / `2 ms` / `5 ms` | `Off` | `Audio` モードでの先読み。メイン入力を遅らせ、同じ段数を PDC として報告する。オートメーション対象外 |
| `sync_phase` | Sync Phase | `-50.0 〜 +50.0 %` | `0.0 %` | `Sync` モードでの位相シフト。周期に対する割合でエンベロープの開始位置をずらす |

## インストールとビルド

### インストール

#### インストーラー版（推奨）

1. リリースページから `SD-Duck-<バージョン>-win64-setup.exe` をダウンロードして実行します。`SD-Duck.vst3` は次のディレクトリに配置されます。
   ```text
   C:\Program Files\Common Files\VST3\SD-Audio\SD-Duck.vst3
   ```
   Windows SmartScreen の警告が表示された場合は、「詳細情報」を選択してから「実行」を選択します。
2. DAW を起動し、VST3 プラグインの再スキャンを実行します。

#### ZIP 版（手動配置）

1. リリースページから取得、またはビルドした `SD-Duck.vst3` フォルダを次のディレクトリに配置します。
   ```text
   C:\Program Files\Common Files\VST3\SD-Duck.vst3
   ```
   `C:\Program Files\Common Files\VST3\SD-Audio\` サブフォルダに配置しても構いません。
2. DAW を起動し、VST3 プラグインの再スキャンを実行します。

### ビルド手順（Windows x64）

必要環境: Windows 10 / 11 (x64)、CMake 3.22 以上、Visual Studio 2022（C++ デスクトップ開発ワークロード）、Git（JUCE 8.0.6 は自動取得）

```powershell
# 1. リポジトリを取得
git clone https://github.com/SagyouDarui900/SD-Duck.git
cd SD-Duck

# 2. CMake 構成
cmake -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release

# 3. Release ビルド
cmake --build build --config Release --target SD-Duck_VST3
```

ビルド完了後、`build/SD-Duck_artefacts/Release/VST3/SD-Duck.vst3` が生成され、`C:\Program Files\Common Files\VST3\` へ自動配置されます（`C:\Program Files\` への書き込みには管理者権限が必要な場合があります）。

### テスト

```powershell
ctest --test-dir build -C Release --output-on-failure
```

- `CrossoverFilterTest`: Linkwitz-Riley クロスオーバーの単体テスト
- `DuckingEngineTest`: エンベロープおよびダッキング処理の単体テスト
- `ProcessorTest`: プロセッサおよび状態保存の統合テスト（ファクトリープリセット、バイパス時の状態リセット、Lookahead と PDC、A/B スロットの永続化、Sync 位相シフトを含む）

## 仕様上の補足

### ディレクトリ構成

```text
SD-Duck/
├── .github/workflows/
│   └── build.yml            # Linux / Windows / ASan・UBSan ビルド・テスト、pluginval 検証、リリース用ワークフロー
├── CMakeLists.txt
├── LICENSE
├── README.md                # 日本語
├── README.en.md             # 英語
├── Resources/
│   └── Fonts/               # Audiowide, Share Tech Mono (SIL OFL 1.1)
├── Source/
│   ├── BiquadFilter.h
│   ├── CrossoverFilter.h
│   ├── DuckingEngine.h
│   ├── PluginEditor.*       # GUI エディタ
│   ├── PluginProcessor.*    # オーディオプロセッサ・APVTS
│   └── ui/
│       └── RetroLookAndFeel.h
└── Tests/
    ├── CrossoverFilterTest.cpp
    ├── DuckingEngineTest.cpp
    └── ProcessorTest.cpp
```

## 注意事項

- 本プラグインは生成 AI のサポートを受けて作成されました。個別の環境依存の不具合や機能追加要望には対応できない場合があります。不具合修正等のプルリクエストは受け付けています。
- 本ソフトウェアの使用によって生じた損害や障害について、作成者は責任を負いません。
- v0.5.0 の挙動変更: ファクトリープリセットが 0 個から 12 個になりました。A/B スロットは従来は読み込み時に破棄されていましたが、プロジェクト保存に残るようになりました。バイパス中は解析状態をリセットするため、解除後に古い減衰は残りません。
- v0.6.0 の挙動変更: サイドバーを廃止し、画面サイズを 800×600 にしました。レイテンシの報告をメッセージスレッドへ移し、周波数の手入力は単位なしを Hz とし、無効な入力は現在の値を維持します。カーブ計算の範囲外アクセスを防ぐため値を制限しました。

## ライセンス

- **本体ソースコード**: [GNU General Public License v3.0](https://www.gnu.org/licenses/gpl-3.0.html)（Copyright (c) 2026 🈂️行、`LICENSE` を参照）
- **JUCE 8 でビルドした VST3 バイナリ**: JUCE 8 は AGPLv3 / 商用ライセンスの二択です。AGPLv3 で配布するバイナリには AGPLv3 の条件が適用されます。商用ライセンスへの変更は今後の検討事項です。
- **組み込みフォント** (`Audiowide`, `Share Tech Mono`): SIL Open Font License 1.1（`Resources/Fonts/Audiowide-OFL.txt`, `Resources/Fonts/ShareTechMono-OFL.txt`）
- **JUCE 8**: [JUCE ライセンス条項](https://juce.com/juce-8-licence/) に準拠します。

なお、この節は法的助言ではなく、自作コードのライセンスと JUCE 8 リンク済みバイナリの条件を分けて示す表記の整理です。
