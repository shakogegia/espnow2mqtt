#!/usr/bin/env node
// The translations of the ESP-NOW page and of the integration.
//
//   node tools/translations.mjs            checks them, and says what has no translation yet
//   node tools/translations.mjs --strict   fails for that too, as for a new version
//   node tools/translations.mjs --write    makes them ready to be translated, see below
//
// The page has its texts in English in its code, and languages/<code>.json has the translation of each
// one. The integration has them in translations/<code>.json, in Home Assistant's format.
//
// --write adds each new text of the page to languages/<code>.json with "" as its translation, and
// removes those that the page no longer has. From translations/<code>.json it removes what has another
// text in English now. Home Assistant shows what is missing in English. So run it, fill in what it
// lists, and run it again without an option. tools/translated.json has the English texts of the
// integration as they were at the last --write.

import { readFileSync, readdirSync, writeFileSync } from "node:fs";
import { join, relative } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const ROOT = fileURLToPath(new URL("..", import.meta.url));
const INTEGRATION = join(ROOT, "custom_components/espnow2mqtt");
const PAGE = join(INTEGRATION, "frontend");
const TRANSLATED = join(ROOT, "tools/translated.json");
const NOT_THE_PAGE = ["lit.js", "styles.js", "language.js", "html.js"];

// The strings and templates in a file. A template is { tag, strings }, and a string { text }.
export function literals(source) {
  const found = [];
  const cooked = (raw) => JSON.parse(`"${raw.replace(/\\([`$'])/g, "$1").replace(/(?<!\\)"/g, '\\"').replace(/\n/g, "\\n")}"`);
  const lineAt = (at) => source.slice(0, at).split("\n").length;
  let at = 0;
  // Until the } that closes this expression, or the end of the file
  function code() {
    let depth = 0;
    let before = ""; // the last thing that was no space
    while (at < source.length) {
      const char = source[at];
      const rest = source.slice(at, at + 2);
      if (rest === "//") at = (source.indexOf("\n", at) + 1 || source.length + 1) - 1;
      else if (rest === "/*") at = source.indexOf("*/", at) + 2;
      else if (char === '"' || char === "'") {
        const start = at++;
        while (source[at] !== char) at += source[at] === "\\" ? 2 : 1;
        found.push({ text: cooked(source.slice(start + 1, at++)), line: lineAt(start), at: start, end: at, before });
        before = char;
      } else if (char === "`") template(before);
      else if (char === "/" && /^$|[(,=:[!&|?{};>]$|\breturn$/.test(before)) {
        let inClass = false;
        for (at++; inClass || source[at] !== "/"; at++) {
          if (source[at] === "\\") at++;
          else if (source[at] === "[") inClass = true;
          else if (source[at] === "]") inClass = false;
        }
        at++;
        before = "/";
      } else if (char === "}" && depth-- === 0) return;
      else {
        if (char === "{") depth++;
        const word = /^[\w$]+/.exec(source.slice(at, at + 60))?.[0] ?? char;
        if (word.trim()) before = word;
        at += word.length;
      }
      if (char === "`") before = "`";
    }
  }
  function template(tag) {
    const one = { tag: /^[a-z]\w*$/i.test(tag) ? tag : "", strings: [], line: lineAt(at), at };
    found.push(one);
    let start = ++at;
    const end = () => one.strings.push(cooked(source.slice(start, at)));
    while (source[at] !== "`") {
      if (source[at] === "\\") at += 2;
      else if (source.startsWith("${", at)) {
        end();
        at += 2;
        code();
        start = ++at;
      } else at++;
    }
    end();
    at++;
  }
  code();
  return found;
}

// Whether a string looks like something that a person reads: it starts with a capital letter, ends as
// a sentence, or goes on after a value. "bridge back" can be the class of an element.
export const looksLikeText = (text) =>
  /^\W*\p{Lu}(?:[\p{L}'’-]*\p{Ll}(?:[ ,.:?]|$)|[\p{L}-]* \p{Ll})/u.test(text) ||
  /\p{L}{2}[ ,]+.*\p{L}[.?!]$/u.test(text) ||
  /^…,? \p{Ll}{2,}/u.test(text);

export async function pageTexts(folder = PAGE) {
  const { keyOf, partsOf } = await import(pathToFileURL(join(PAGE, "language.js")));
  const keys = new Map(); // with the place of the first one
  const untagged = [];
  for (const file of readdirSync(folder).filter((name) => name.endsWith(".js")).sort()) {
    if (NOT_THE_PAGE.includes(file)) continue;
    const source = readFileSync(join(folder, file), "utf8");
    const allowed = source.split("\n").map((line) => line.includes("// not translated"));
    for (const { tag, strings, text, line, before } of literals(source)) {
      const place = `${file}:${line}`;
      const add = (key) => keys.has(key) || keys.set(key, place);
      if (tag === "html") partsOf(strings).forEach((part) => part.key && add(part.key));
      else if (tag === "say" || tag === "mark") add(keyOf(strings));
      else if (!allowed[line - 1] && before !== "from" && looksLikeText(text ?? strings.join("…"))) {
        untagged.push(`${place}: ${text ?? strings.join("…")}`);
      }
    }
  }
  return { keys, untagged };
}

const read = (path) => JSON.parse(readFileSync(path, "utf8"));
const write = (path, data) => writeFileSync(path, `${JSON.stringify(data, null, 2)}\n`);
const flat = (data, path = "") =>
  Object.entries(data).flatMap(([key, value]) =>
    typeof value === "string" ? [[path + key, value]] : flat(value, `${path}${key}.`),
  );

// What a translation has to keep: the values, and on the page also the links and the bold parts
const slots = (text, isPage) =>
  (text.match(isPage ? /\{\d+\}|<\/?[a-z]+\d*>/g : /\{\w+\}|https?:[^\s)]+|`[^`]*`/g) ?? []).sort().join(" ");

function problemWith(english, translation, isPage, code) {
  if (typeof translation === "object") {
    const forms = new Intl.PluralRules(code).resolvedOptions().pluralCategories;
    const missing = forms.filter((form) => !translation[form]);
    if (missing.length) return `has no form for ${missing.join(", ")}`;
  }
  for (const text of typeof translation === "object" ? Object.values(translation) : [translation]) {
    const [has, needs] = [slots(text, isPage), slots(english, isPage)];
    if (has !== needs) return `has "${has}" in place of "${needs}"`;
    // Home Assistant reads '{ as the start of a quotation
    if (!isPage && text.includes("'{")) return "has '{, so use ’ there";
  }
  return "";
}

async function check(isStrict) {
  const { LANGUAGES } = await import(pathToFileURL(join(PAGE, "language.js")));
  const { keys, untagged } = await pageTexts();
  const wrong = untagged.map((text) => `This text needs say\`…\`, or "// not translated" behind it: ${text}`);
  const missing = [];
  const files = (folder) => readdirSync(folder).filter((f) => f !== "en.json").sort().join();
  const wanted = LANGUAGES.map((code) => `${code}.json`).join();
  for (const folder of [join(PAGE, "languages"), join(INTEGRATION, "translations")]) {
    if (files(folder) !== wanted) wrong.push(`${relative(ROOT, folder)} needs the files of LANGUAGES in language.js`);
  }
  const english = flat(read(join(INTEGRATION, "translations/en.json")));
  const before = new Map(flat(read(TRANSLATED)));
  for (const code of LANGUAGES) {
    const page = read(join(PAGE, `languages/${code}.json`));
    for (const [key, place] of keys) {
      if (!page[key]) missing.push(`${code}, ${place}: ${key}`);
      else if (problemWith(key, page[key], true, code)) {
        wrong.push(`${code}, ${place}: ${key}\n    ${problemWith(key, page[key], true, code)}`);
      }
    }
    for (const key of Object.keys(page)) {
      if (!keys.has(key)) missing.push(`${code}, no longer on the page: ${key}`);
    }
    const integration = new Map(flat(read(join(INTEGRATION, `translations/${code}.json`))));
    for (const [path, text] of english) {
      const translation = integration.get(path);
      integration.delete(path);
      if (!translation) missing.push(`${code}, ${path}: ${text}`);
      else if (before.get(path) !== text) missing.push(`${code}, ${path} has another text now: ${text}`);
      else if (problemWith(text, translation)) wrong.push(`${code}, ${path} ${problemWith(text, translation)}`);
    }
    for (const path of integration.keys()) missing.push(`${code}, ${path} is not in en.json any more`);
  }
  for (const text of wrong) console.log(`Error: ${text}`);
  for (const text of missing) console.log(`Not translated: ${text}`);
  if (missing.length) {
    const what = `${missing.length} translations are missing or old. Until then, those texts are in English.`;
    // GitHub shows it at the top of the run
    if (process.env.GITHUB_ACTIONS && !isStrict) console.log(`::warning title=Translations::${what}`);
    else console.log(`\n${what}\nRun node tools/translations.mjs --write, and translate what it lists.`);
  }
  if (!wrong.length && !missing.length) console.log(`${keys.size + english.length} texts, in ${LANGUAGES.length + 1} languages`);
  return wrong.length === 0 && !(isStrict && missing.length);
}

async function makeReady() {
  const { LANGUAGES } = await import(pathToFileURL(join(PAGE, "language.js")));
  const { keys } = await pageTexts();
  const english = read(join(INTEGRATION, "translations/en.json"));
  const before = new Map(flat(read(TRANSLATED)));
  // In the order of the English file, with only what is still right
  const keep = (texts, translations, path = "") =>
    Object.fromEntries(
      Object.entries(texts).flatMap(([key, text]) => {
        const old = translations?.[key];
        if (typeof text !== "string") {
          const inside = keep(text, old, `${path}${key}.`);
          return Object.keys(inside).length ? [[key, inside]] : [];
        }
        return old && before.get(path + key) === text ? [[key, old]] : [];
      }),
    );
  for (const code of LANGUAGES) {
    const page = join(PAGE, `languages/${code}.json`);
    const old = read(page);
    write(page, Object.fromEntries([...keys.keys()].map((key) => [key, old[key] ?? ""])));
    const integration = join(INTEGRATION, `translations/${code}.json`);
    write(integration, keep(english, read(integration)));
  }
  write(TRANSLATED, english);
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const [option] = process.argv.slice(2);
  if (option === "--write") await makeReady();
  process.exitCode = (await check(option === "--strict")) ? 0 : 1;
}
