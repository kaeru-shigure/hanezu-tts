# 出典と加工内容

英語の読み変換に使用したソースとデータの出典。各原資料には個別の利用条件がある。

## モデルと実装

- [Google Mecari](https://github.com/google/mecari/releases/tag/models-20261212) の公開モデルを保存し、重みを追加学習・補間・量子化した。公開モデルの説明は [Mecari README](https://github.com/google/mecari#models) を参照。英語読みと数値変換に限定し、外部のローマ字表を読み込むよう変更した。
- [Subako NLP](https://github.com/google/subako-nlp)、[Gloop](https://github.com/abseil/gloop)、[Abseil](https://github.com/abseil/abseil-cpp)、[FlatBuffers](https://github.com/google/flatbuffers)、[xxHash](https://github.com/Cyan4973/xxHash)、[MARISA](https://github.com/s-yata/marisa-trie) の一部をビルドに使用。Gloop のメモリ確保処理と Subako NLP の英字処理を WASM 用に変更した。

## 英字と読み

- [VOICEVOX kanalizer-dataset](https://huggingface.co/datasets/VOICEVOX/kanalizer-dataset) と [manju-summoner/eiyomi data](https://github.com/manju-summoner/eiyomi/tree/main/data) の読み、語彙、評価リストを抽出・正規化して選別した。固定辞書の拡張では VOICEVOX 版（9920e8f5503e17a8b0647e0265e47923255df5dd）と eiyomi の dataset_relabeled.jsonl（295bd00e0ad646b791d0dfdeb571a946ff39c8d9）を比較し、発音と表記を照合して候補から読みを選んだ。両者の著作権表示は [eiyomi-VOICEVOX.txt](eiyomi-VOICEVOX.txt) を参照。
- [SudachiDict](https://github.com/WorksApplications/SudachiDict)、[azooKey](https://github.com/azooKey/azooKey_dictionary_storage)、[Mozc](https://github.com/google/mozc) の英字見出しと読みを抽出した。UniDic 等の来歴は [SudachiDict-LEGAL.txt](SudachiDict-LEGAL.txt) と [mozc-oss.txt](mozc-oss.txt) にある。
- [jamesohortle の loanwords_gairaigo](https://github.com/jamesohortle/loanwords_gairaigo) に収録された [EDRDG の JMdict](https://www.edrdg.org/jmdict/edict_doc.html) 由来の確認済み項目と [JTCA 外来語（カタカナ）表記ガイドライン](https://www.jtca.org/standardization/katakana_guide_3_20171222.pdf) の表を選別し、照合に使用した。元資料の説明は [loanwords_gairaigo.md](loanwords_gairaigo.md) にある。
- [CMUdict](https://github.com/cmusphinx/cmudict) の英語発音を照合・音素モデル学習・候補再評価に使用した。音素を番号に変換して辞書を圧縮した。

## カタカナ表記の照合

- [pyopenjtalk-plus 0.4.1.post10](https://github.com/tsukumijima/pyopenjtalk-plus) 同梱の Open JTalk 辞書から、カタカナだけの表層形と最小コストを抽出した。著作権表示と利用条件は [NAIST-JDIC.txt](NAIST-JDIC.txt) に記載した。
- [Mozc](https://github.com/google/mozc) の辞書からカタカナの表層形と出現コストを抽出した。表層形ごとに辞書別のコストを量子化し、読み候補の評価に使用した。
- 英字とカナの対応を学習する際には、英語の綴りと CMUdict の音素列を整列し、カナ列の確率を推定するモデルを作成した。複数の綴りに共通する規則に重みを与え、学習用の語群だけで補助例を生成した。

## 日本語・英語の単言語頻度

rank.bin.gz に収録する日本語の頻度表、カナ使用例の集計表、英語の頻度表には [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) を適用する。各表は次の資料から必要な項目を抽出・集計し、バイナリに変換した。

- [Robyn Speer ほか、wordfreq 3.1.1](https://github.com/rspeer/wordfreq) の日本語・英語データ。原資料別の出典表示は [wordfreq-METADATA.txt](wordfreq-METADATA.txt) の License 節にある。
- [ウィキペディア日本語版の投稿者、2026-12-01 標準名前空間の見出し](https://dumps.wikimedia.org/jawiki/20261201/jawiki-20261201-all-titles-in-ns0.gz)。見出しの括弧による曖昧さ回避部分を除いた。英語との言語間リンクは使用していない。

## 英大文字の読み分け

- [NAIST-JDIC](NAIST-JDIC.txt)（pyopenjtalk-plus 0.4.1.post10 同梱版）の全角と半角の英大文字見出しを照合し、固定辞書と単位表を優先した。読みが競合するもの、字名の別表記、短くて裏付けのない読みなどを除き、379 語を `uppercase.h` に収録した。字名読みを確認した 4 文字の略語 141 語と、3 文字の略語の情報を `uppercase_usage.h` に反映した。両表は `reader.wasm` に含まれる。
- `uppercase_usage.h` の 3 文字の表記情報は、[ウィキペディア日本語版の投稿者、2026-12-01 版の見出し](https://dumps.wikimedia.org/jawiki/20261201/jawiki-20261201-all-titles-in-ns0.gz)を加工した。括弧による曖昧さ回避部分を除き、小文字を含む表記のある英字見出しから NAIST-JDIC で字名読みを確認した語を除いた。大文字にそろえた 1,312 種の表記を [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) の条件で提供する。
