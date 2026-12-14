# 朱華TTS (hanezu-tts)

![Hanezu TTS](hanezu_tts_logo.svg)

1.7Mパラメーターの軽量日本語TTSです。  
詳細はモデルカードを参照してください。

Demo: https://kaeru-shigure.github.io/hanezu-tts/

Pretrained Model: https://huggingface.co/kaeru-shigure/hanezu-tts

Python版・ブラウザ版ともに、上記リポジトリの `main` ブランチ直下にある
`weight.safetensors` と `config.json` を使用します。
Python版はローカルにないモデルファイルを自動でダウンロードします。

## Setup

```bash
cd hanezu-tts
uv venv --python 3.12 .venv
source .venv/bin/activate
uv pip install -e .
```

## Usage

```bash
hanezu-tts synth "こんにちは。今日はいい天気ですね？" -o out.wav
hanezu-tts synth "速く話します。" --speed 1.5 --device cpu
echo "標準入力も使えます。" | hanezu-tts synth -o out.wav
hanezu-tts download
hanezu-tts serve --host 127.0.0.1 --port 8000 --device auto
```

- `GET /` または `GET /index.html`：テキスト入力、話速スライダー、再生・ダウンロード機能を備えたWeb UIを表示します。
- `POST /inference`：JSON `{"text": "...", "speed": 1.0}` を送信すると、`audio/wav`（16ビットPCM）を返します。
- `GET /inference?text=...&speed=1.0`：POSTと同じ処理を行います。
- `GET /health`：使用デバイスとサンプリングレートを返します。

```bash
curl -X POST localhost:8000/inference -H 'Content-Type: application/json' \
     -d '{"text": "こんにちは", "speed": 1.2}' -o out.wav
```

## Python

```python
from hanezu_tts.model import HanezuTTS

tts = HanezuTTS.load(device="auto")
audio = tts.synthesize("こんにちは。", speed=1.0)  # float32のNumPy配列、tts.sample_rate Hz
```

## 英語と数字・単位の読み

Python 版とブラウザ版は、Mecari の `foreign_to_kana` を追加学習したモデルと C++ 製の読み変換を共用します。ビルド済みの WASM、モデル、外部辞書を同梱しているため、利用時に C++ や Emscripten の準備は不要です。

```python
from hanezu_tts.frontend import normalize_text

print(normalize_text("Anthropicのモデルを1minで試す。"))
# アンソロピックのモデルをイップンで試す。

print(normalize_text("Wi-FiとUSB-C、FYI、TCP / IP、5GB/s"))
# ワイファイとユーエスビーシー、エフワイアイ、ティーシーピーアイピー、ゴギガバイトマイビョウ
```

[補正辞書](src/hanezu_tts/mecari_data/corrections.tsv) と [単位表](src/hanezu_tts/mecari_data/units.tsv) を編集すると、WASM を変更せずに読みを指定できます。[変換範囲、辞書の更新方法、テスト、開発者向けビルド手順](mecari/README.md) を参照してください。

## LICENSE

MIT License

第三者のソース、モデル、辞書にはそれぞれの利用条件が適用されます。[英語読みの出典](src/hanezu_tts/mecari_data/licenses/README.md) と [ブラウザ版のライセンス](browser/public/licenses/NOTICE.txt) を参照してください。
