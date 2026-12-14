import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { Mecari } from "../src/frontend/mecari.ts";
import { splitInput } from "../src/frontend/split.ts";

const read = (path) => readFileSync(new URL(path, import.meta.url));
const lock = JSON.parse(read("../assets.lock.json"));
const { assets } = JSON.parse(read("../public/assets/manifest.json"));
const load = async (name) => {
  const bytes = read(
    "../../src/hanezu_tts/mecari_data/" + name.split("/").at(-1),
  );
  const asset = assets.find((a) => a.file === name);
  assert.equal(bytes.length, asset.bytes, name);
  const hash = createHash("sha256").update(bytes).digest("hex");
  assert.equal(hash, lock[name].sha256, name);
  assert.equal(asset.url, name + "?v=" + hash.slice(0, 16));
  return Uint8Array.from(bytes);
};
const reader = await Mecari.load(load);
for (const [text, expected] of JSON.parse(read("../../tests/mecari.json"))) {
  const chunks = await splitInput(text, reader);
  assert.deepEqual(
    chunks.map((c) => c.text),
    expected,
    text,
  );
}
for (const name of ["corrections.tsv", "units.tsv"]) {
  const table = new TextDecoder().decode(await load("mecari/" + name));
  const rows = table
    .split(/\r?\n/)
    .filter((row) => row && !row.startsWith("#"));
  for (const row of rows) {
    const [word, kana] = row.split("\t");
    const [src, expected] =
      name === "units.tsv" ? ["5 " + word, "ゴ" + kana] : [word, kana];
    assert.deepEqual(
      await splitInput(src, reader),
      [{ text: expected, start: 0, end: src.length }],
      src,
    );
  }
  console.log(name, rows.length);
}
const mixed = "😄Anthropic！\n１　kgだ。";
const parts = await splitInput(mixed, reader);
assert.deepEqual(
  parts.map((c) => mixed.slice(c.start, c.end)),
  ["😄Anthropic！", "１　kgだ。"],
);
const joined = "1 kg hello";
const short = await splitInput(joined, reader, 7);
assert.deepEqual(
  short.map((c) => joined.slice(c.start, c.end)),
  ["1 kg", "hello"],
);
const custom = await Mecari.load((name) =>
  name === "mecari/corrections.tsv"
    ? Promise.resolve(
        new TextEncoder().encode(
          "example\tサンプル\nJAXA\tカスタム\nfyi\tオシラセ\nusb-c\tコネクタ\nA/B\tテスト\n",
        ),
      )
    : load(name),
);
assert.equal(custom.read("Example"), "サンプル");
assert.equal(custom.read("JAXA FYI GB"), "カスタム オシラセ ギガバイト");
assert.equal(custom.read("USB-C A/B"), "コネクタ テスト");
assert.equal(custom.read("USB - C A / B"), "コネクタ テスト");
assert.equal(reader.read("A".repeat(60)), "A".repeat(60));

// The tokenizer must pass the entire token to the reader for dictionary lookup.
for (const token of [
  "USB-C",
  "TCP/IP",
  "A-B/C",
  "A / B",
  "A - N",
  "5 GiB / s",
  "5 km/h",
  "3m2",
]) {
  const spans = [];
  await splitInput(token, {
    read(span) {
      spans.push(span);
      return span;
    },
  });
  assert.deepEqual(spans, [token]);
}

// Keep the full measured expression in one source selection, including
// normalized spaces and all letters of the unit phrase.
for (const [term, kana] of [
  ["5 miles per hour", "ゴマイルマイジ"],
  ["５  square　meters", "ゴヘイホウメートル"],
  ["2 kilowatt hours", "ニキロワットアワー"],
  ["3 GiB / s", "サンギビバイトマイビョウ"],
  ["3 GiB/s", "サンギビバイトマイビョウ"],
  ["3m²", "サンヘイホウメートル"],
  ["ＵＳＢ－Ｃ", "ユーエスビーシー"],
  ["ＴＣＰ／ＩＰ", "ティーシーピーアイピー"],
]) {
  const text = term + " hello";
  const result = await splitInput(text, reader, [...kana].length);
  assert.deepEqual(
    result.map((p) => p.text),
    [kana, "ハロー"],
    term,
  );
  assert.deepEqual(
    result.map((p) => text.slice(p.start, p.end)),
    [term, "hello"],
    term,
  );
}
// Collapsing an internal separator must not move an earlier word's end.
for (const term of ["A / B", "Ａ　－  Ｎ", "Wi  -\t Fi"]) {
  const text = "world " + term + " hello";
  const chunks = await splitInput(text, reader, 5);
  assert.deepEqual(
    chunks.map((p) => text.slice(p.start, p.end)),
    ["world", term, "hello"],
  );
}
const customUnits = await Mecari.load((name) =>
  name === "mecari/units.tsv"
    ? Promise.resolve(new TextEncoder().encode("GBps\tカスタム\n"))
    : load(name),
);
assert.equal(customUnits.read("3GBps"), "サンカスタム");
assert.equal(customUnits.read("3Gbps"), "サンギガビットマイビョウ");
