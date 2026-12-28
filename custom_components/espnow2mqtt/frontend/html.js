// The html`…` of Lit, with its texts in the language of the user. language.js says how.

import { html as litHtml } from "./lit.js";
import { translated } from "./language.js";

export const html = (strings, ...values) => litHtml(...translated(strings, values));
