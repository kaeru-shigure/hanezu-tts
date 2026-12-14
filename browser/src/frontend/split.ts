import type { Chunk } from "../runtime/protocol";
interface Mapped {
  char: string;
  start: number;
  end: number;
}
export interface EnglishReader {
  read(span: string): string | Promise<string>;
}
// Python's Unicode whitespace also contains NEXT LINE and information separators.
const whitespace = /[\s\u0085\u001c-\u001f]/u;
const horizontal = /[^\S\n]|[\u0085\u001c-\u001f]/u;
const delimiter = /[、。！？!?\n「」『』()]/;
// Keep in sync with SPAN in src/hanezu_tts/mecari.py. Only numeric spans
// admit powers. Links inside English words must not consume dates or ranges.
const quantity = /(?<![\d,.])(?:\d{1,3}(?:,\d{3})+|\d+)(?:\.\d+)?[ \t　]*/
  .source;
const compoundUnit =
  /[a-zA-Z]+(?:[23]?[ \t　]*\/[ \t　]*[a-zA-Z]+[23]?|[23])(?![a-zA-Z\d_']|[ \t　]*[-/]|[.,]\d)/
    .source;
// The fallback must not consume a partial denominator such as s in 3m/s12.
const englishWords =
  /[a-zA-Z'][a-zA-Z' \t　]*(?:[-/][ \t　]*(?![a-zA-Z]+(?:[\d_]|[.,]\d))[a-zA-Z][a-zA-Z' \t　]*)*/
    .source;
const englishPattern = new RegExp(
  `${quantity}(?:${compoundUnit}|${englishWords})|${englishWords}`,
  "g",
);

// Keep unchanged spaces and word boundaries aligned with textarea selections.
// A numeric prefix and its unit can collapse into one spoken word.
function mapSpan(source: Mapped[], reading: string, target: Mapped[]) {
  const pieces = reading.match(/ +|[^ ]+/g) ?? [];
  let cursor = 0;
  // Blanks next to a silent link belong to the linked word, even in the
  // middle of a sentence. Keep their UTF-16 positions in the source map.
  const spaces = source.map((x) => x.char === " ");
  let joined =
    spaces.filter(Boolean).length - pieces.filter((s) => s === " ").length;
  for (let i = 1; joined > 0 && i < source.length - 1; i++) {
    if (source[i].char !== "-" && source[i].char !== "/") continue;
    const left = i - (spaces[i - 1] ? 2 : 1);
    const right = i + (spaces[i + 1] ? 2 : 1);
    if (
      /[A-Za-z]/.test(source[left]?.char ?? "") &&
      /[A-Za-z]/.test(source[right]?.char ?? "")
    ) {
      joined -= right - left - 2;
      spaces[i - 1] = spaces[i + 1] = false;
    }
  }
  for (const [index, piece] of pieces.entries()) {
    const start = cursor;
    if (piece === " ") cursor++;
    else {
      while (cursor < source.length && !spaces[cursor]) cursor++;
      // A unit may contain multiple words, as in "5 miles per hour".
      for (
        let i = 0;
        index === 0 && i < joined && cursor < source.length;
        i++
      ) {
        cursor++;
        while (cursor < source.length && !spaces[cursor]) cursor++;
      }
    }
    const letters = [...piece];
    const width = cursor - start;
    for (const [k, char] of letters.entries()) {
      const a = start + Math.floor((k * width) / letters.length);
      const b = start + Math.floor(((k + 1) * width) / letters.length);
      target.push({
        char,
        start: source[a]?.start ?? source.at(-1)!.end,
        end: b ? source[b - 1].end : source[0].start,
      });
    }
  }
}

export async function splitInput(
  input: string,
  english: EnglishReader,
  limit = 256,
): Promise<Chunk[]> {
  if (!Number.isInteger(limit) || limit < 1)
    throw new Error("Invalid chunk limit");
  let chars: Mapped[] = [];
  for (const segment of new Intl.Segmenter("ja", {
    granularity: "grapheme",
  }).segment(input)) {
    const normalized = [...segment.segment.normalize("NFKC")],
      end = segment.index + segment.segment.length;
    // Keep source offsets in UTF-16 for textarea slicing; count model text in Unicode code points.
    normalized.forEach((char, i) =>
      chars.push({
        char,
        start:
          segment.index +
          Math.floor((i * segment.segment.length) / normalized.length),
        end:
          segment.index +
          Math.floor(((i + 1) * segment.segment.length) / normalized.length),
      }),
    );
  }
  const collapsed: Mapped[] = [];
  for (const item of chars) {
    if (horizontal.test(item.char)) {
      if (collapsed.at(-1)?.char === " ")
        collapsed[collapsed.length - 1].end = item.end;
      else collapsed.push({ ...item, char: " " });
    } else collapsed.push(item);
  }
  while (collapsed.length && whitespace.test(collapsed[0].char))
    collapsed.shift();
  while (collapsed.length && whitespace.test(collapsed.at(-1)!.char))
    collapsed.pop();
  chars = [];
  const normalized = collapsed.map((x) => x.char).join("");
  let offset = 0,
    point = 0;
  for (const match of normalized.matchAll(englishPattern)) {
    const span = match[0];
    if (!/[a-zA-Z]/.test(span)) continue;
    // RegExp indices are UTF-16 offsets. Mapped entries are code points.
    while (offset < match.index) {
      const item = collapsed[point++];
      chars.push(item);
      offset += item.char.length;
    }
    // The pattern only matches BMP characters.
    const source = collapsed.slice(point, point + span.length);
    mapSpan(source, await english.read(span), chars);
    point += span.length;
    offset += span.length;
  }
  while (point < collapsed.length) chars.push(collapsed[point++]);
  const result: Chunk[] = [];
  let cursor = 0;
  const append = (part: Mapped[]) => {
    const flat: Mapped[] = [];
    for (const x of part) {
      if (whitespace.test(x.char)) {
        if (flat.at(-1)?.char === " ") flat[flat.length - 1].end = x.end;
        else flat.push({ ...x, char: " " });
      } else flat.push(x);
    }
    while (flat[0]?.char === " ") flat.shift();
    while (flat.at(-1)?.char === " ") flat.pop();
    while (flat.length) {
      let cut = Math.min(limit, flat.length);
      if (flat.length > limit) {
        let comma = -1;
        for (let i = 0; i < limit; i++)
          if ("、,，".includes(flat[i].char)) comma = i;
        if (comma > 0) cut = comma + 1;
      }
      const chunk = flat.splice(0, cut);
      while (chunk[0]?.char === " ") chunk.shift();
      while (chunk.at(-1)?.char === " ") chunk.pop();
      if (chunk.length)
        result.push({
          text: chunk.map((x) => x.char).join(""),
          start: chunk[0].start,
          end: chunk.at(-1)!.end,
        });
    }
  };
  while (cursor < chars.length) {
    let end = cursor;
    while (end < chars.length && !delimiter.test(chars[end].char)) end++;
    const content = chars.slice(cursor, end);
    while (end < chars.length && delimiter.test(chars[end].char)) end++;
    if (content.some((c) => !whitespace.test(c.char)))
      append(chars.slice(cursor, end));
    cursor = end;
  }
  return result;
}
