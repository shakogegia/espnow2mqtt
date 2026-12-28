// The page in the language that the user has in Home Assistant.
//
// The code has every text in English, and that is also the key of its translation in
// languages/<code>.json. So a new or changed text is in English until somebody translates it.
//
//   html`<p>The bridge is <b>${state}</b>.</p>`   is translated by itself, as "The bridge is <b>{1}</b>."
//   say`${name} is offline`                       translates any other text, as "{1} is offline"
//   mark`The bridge is full.`                     only says that this is a text, for a table that is
//                                                 made before the language is known. sayMarked()
//                                                 translates it later
//
// Always write whole sentences, because other languages put their words in another order.
// For a number, write one text for 1 and one for the rest. A language with more forms than that has
// an object with them in place of the second text, by the names of Intl.PluralRules.
//
// tools/translations.mjs finds the texts that have no translation, and the ones that lack a tag.

export const LANGUAGES = ["de", "es", "fr", "nl"];

let texts;
let plurals;
let lists; // such as "A, B and C"
let numbers;
let templates; // of this language, by the strings of the English one

// Home Assistant also has languages such as es-419 and de-CH
export const languageFor = (code = "en") =>
  [code, code.split("-")[0]].find((known) => LANGUAGES.includes(known)) ?? "en";

// Without translations, the numbers and lists are in English too
export function setTexts(code, translations) {
  texts = translations;
  const known = Object.keys(texts).length ? code : "en-GB"; // en-US has a comma before "and"
  plurals = new Intl.PluralRules(known);
  lists = new Intl.ListFormat(known);
  numbers = [0, 1, 2, 3].map(
    (digits) => new Intl.NumberFormat(known, { useGrouping: false, maximumFractionDigits: digits, minimumFractionDigits: digits }),
  );
  templates = new WeakMap();
}
setTexts("en", {});

export async function loadLanguage(code) {
  if (code === "en") return {};
  try {
    const response = await fetch(new URL(`languages/${code}.json`, import.meta.url));
    return response.ok ? await response.json() : {};
  } catch {
    return {}; // then the page is in English
  }
}

// The translation of an English text, if there is one
function find(key, values) {
  const text = Object.hasOwn(texts, key) ? texts[key] : undefined;
  if (typeof text !== "object") return text || undefined;
  const number = values.find((value) => typeof value === "number") ?? 0;
  return text[plurals.select(number)] ?? text.other;
}

export const keyOf = (strings) => strings.reduce((key, text, i) => `${key}{${i}}${text}`);

export function say(strings, ...values) {
  const text = find(keyOf(strings), values);
  if (!text) return String.raw({ raw: strings }, ...values);
  return text.replace(/\{(\d+)\}/g, (_, i) => values[i - 1]);
}

export const mark = ([text]) => text;
export const sayMarked = (text) => find(text, []) ?? text;

export const listOf = (items) => lists.format(items);
// The same for parts of a template
export const listParts = (items) =>
  lists.formatToParts(items.map((_, i) => String(i))).map(({ type, value }) => (type === "element" ? items[value] : value));

// 1.5 in English, and 1,5 in German. With digits, always so many behind the point
export const numberText = (value, digits = String(value).split(".")[1]?.length ?? 0) =>
  numbers[Math.min(digits, 3)].format(value);

// A text that somebody else wrote in English, such as the bridge. known has all of these as keys,
// and a key such as "No answer from {1}" stands for all texts of that form.
export function sayKnown(text, known) {
  if (known.includes(text)) return sayMarked(text);
  for (const key of known.filter((k) => k.includes("{1}"))) {
    const parts = key.split(/\{\d+\}/).map((part) => part.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"));
    const values = new RegExp(`^${parts.join("(.+)")}$`, "s").exec(text)?.slice(1);
    if (values) {
      return (find(key, values) ?? key).replace(/\{(\d+)\}/g, (_, i) => sayKnown(values[i - 1], known));
    }
  }
  return text;
}

// Templates

// In the source of a template, these stand for its values
const VALUE = /\uE000(\d+)\uE001/g;
const TAG = /<(\/?)([a-z][a-z0-9-]*)([^>]*)>/g;
// These are a part of the sentence around them. Every other element has sentences of its own
const INLINE = ["a", "b", "br", "code", "strong"];
const SPOKEN = /\s(aria-label|label|placeholder|title)="([^"]*)"/g;
const hasWords = (text) => /\p{L}/u.test(text.replace(VALUE, ""));

// The start and the end of what one key stands for: without the spaces around it, and without an
// element around all of it
function trim(tokens) {
  let [start, end] = [0, tokens.length];
  const isSpace = ({ text }) => text !== undefined && !text.trim();
  const closing = (from) => {
    let depth = 0;
    for (let i = from; i < end; i++) {
      if (tokens[i].name !== tokens[from].name) continue;
      depth += tokens[i].closes ? -1 : 1;
      if (depth === 0) return i;
    }
    return -1;
  };
  for (;;) {
    const [first, last] = [tokens[start], tokens[end - 1]];
    if (start >= end) return [start, start];
    if (isSpace(first)) start++;
    else if (isSpace(last)) end--;
    else if (first.name === "br" || first.closes) start++;
    else if (last.name === "br" || (last.name && !last.closes)) end--;
    else if (first.name && [-1, end - 1].includes(closing(start))) {
      if (closing(start) === end - 1) end--;
      start++;
    } else if (last.closes && !tokens.slice(start, end).some((t) => t.name === last.name && !t.closes)) end--;
    else return [start, end];
  }
}

// What a template says, as a list of its parts: a string that stays, or a key with what its values
// and its elements stand for
export function partsOf(strings) {
  const source = strings.reduce((all, text, i) => `${all}\uE000${i - 1}\uE001${text}`);
  const parts = [];
  let tokens = [];
  const add = (text, markup = (value) => value) => {
    const values = [];
    const key = text.replace(VALUE, (_, i) => `{${values.push(Number(i))}}`).replace(/\s+/g, " ");
    parts.push({ key, values, markup });
  };
  const flush = () => {
    const [start, end] = trim(tokens);
    const inside = tokens.slice(start, end);
    const raw = (list) => list.map(({ tag, text }) => tag ?? text).join("");
    if (!hasWords(inside.map(({ text }) => text ?? "").join(""))) parts.push(raw(tokens));
    else {
      const tags = {};
      const names = {};
      const open = [];
      const text = inside.map((token) => {
        if (token.text !== undefined) return token.text;
        const { name, closes, tag } = token;
        if (closes) {
          const short = `</${open.splice(open.findLastIndex((o) => o.name === name), 1)[0].short}>`;
          tags[short] = tag;
          return short;
        }
        names[name] = (names[name] ?? 0) + 1;
        const short = `${name}${names[name] > 1 ? names[name] : ""}`; // the second link is <a2>
        if (name !== "br") open.push({ name, short });
        tags[`<${short}>`] = tag;
        return `<${short}>`;
      });
      const joined = text.join("");
      const before = /^\s*/.exec(joined)[0];
      const after = /\s*$/.exec(joined)[0];
      parts.push(raw(tokens.slice(0, start)) + before);
      add(joined.trim(), (value) =>
        value.replace(/<\/?[a-z]+\d*>|[<&]/g, (found) => tags[found] ?? (found === "&" ? "&amp;" : "&lt;")),
      );
      parts.push(after + raw(tokens.slice(end)));
    }
    tokens = [];
  };
  let at = 0;
  for (const { 0: tag, 1: slash, 2: name, index } of source.matchAll(TAG)) {
    if (index > at) tokens.push({ text: source.slice(at, index) });
    at = index + tag.length;
    if (INLINE.includes(name)) {
      tokens.push({ tag, name, closes: Boolean(slash) });
      continue;
    }
    flush();
    let from = 0;
    for (const attribute of tag.matchAll(SPOKEN)) {
      if (!hasWords(attribute[2])) continue;
      const start = attribute.index + attribute[0].length - attribute[2].length - 1;
      parts.push(tag.slice(from, start));
      add(attribute[2], (value) => value.replaceAll("&", "&amp;").replaceAll('"', "&quot;"));
      from = start + attribute[2].length;
    }
    parts.push(tag.slice(from));
  }
  if (at < source.length) tokens.push({ text: source.slice(at) });
  flush();
  return parts;
}

// Lit knows a template by its strings, so each translation of one keeps the same strings
export function translated(strings, values) {
  if (!Object.keys(texts).length) return [strings, ...values];
  if (!templates.has(strings)) templates.set(strings, { parts: partsOf(strings), made: new Map() });
  const { parts, made } = templates.get(strings);
  const source = parts
    .map((part) => {
      if (typeof part === "string") return part;
      const text = find(part.key, part.values.map((i) => values[i])) ?? part.key;
      return part.markup(text).replace(/\{(\d+)\}/g, (_, i) => `\uE000${part.values[i - 1]}\uE001`);
    })
    .join("");
  if (!made.has(source)) {
    const pieces = source.split(VALUE); // text, number, text, number, text
    const next = pieces.filter((_, i) => i % 2 === 0);
    next.raw = next;
    made.set(source, { strings: next, order: pieces.filter((_, i) => i % 2).map(Number) });
  }
  const { strings: next, order } = made.get(source);
  return [next, ...order.map((i) => values[i])];
}
