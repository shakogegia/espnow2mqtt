// How the ESP-NOW page looks. Colors and sizes come from Home Assistant's theme.

import { css } from "./lit.js";

export const styles = css`
  :host {
    display: block;
    min-height: 100%;
    background: var(--primary-background-color);
    color: var(--primary-text-color);
    font-family: var(--ha-font-family-body, Roboto, Noto, sans-serif);
    font-size: 14px;
    line-height: 1.45;
    -webkit-font-smoothing: antialiased;
    --good: var(--success-color, #43a047);
    --warn: var(--warning-color, #ffa600);
    --bad: var(--error-color, #db4437);
    --radius: var(--ha-card-border-radius, var(--ha-border-radius-lg, 12px));
    --line: var(--divider-color, rgba(0, 0, 0, 0.12));
    --tree-line: color-mix(in srgb, var(--secondary-text-color) 45%, transparent);
  }
  *,
  *::before {
    box-sizing: border-box;
  }
  h1,
  h2,
  p,
  dl,
  dd,
  ul,
  ol {
    margin: 0;
    padding: 0;
  }
  ul,
  ol {
    list-style: none;
  }
  h2 {
    font-size: 16px;
    font-weight: 500;
  }
  ha-icon,
  ha-state-icon {
    --mdc-icon-size: 20px;
    flex: none;
  }
  .grow {
    flex: 1;
    min-width: 0;
  }

  header {
    position: sticky;
    top: 0;
    z-index: 2;
    display: flex;
    align-items: center;
    gap: 4px;
    height: var(--header-height, 56px);
    padding: 0 8px 0 4px;
    background: var(--app-header-background-color, var(--primary-color));
    color: var(--app-header-text-color, #fff);
    border-bottom: var(--app-header-border-bottom, none);
  }
  h1 {
    flex: 1;
    min-width: 0;
    margin-left: 12px;
    overflow: hidden;
    font-size: 20px;
    font-weight: 400;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
  main {
    display: flex;
    flex-direction: column;
    gap: 16px;
    max-width: 1040px;
    margin: 0 auto;
    padding: 16px 16px 96px;
  }

  button,
  .button,
  a.icon {
    display: inline-flex;
    align-items: center;
    justify-content: center;
    gap: 8px;
    min-height: 40px;
    padding: 0 16px;
    border: 0;
    border-radius: var(--ha-border-radius-pill, 9999px);
    background: color-mix(in srgb, var(--primary-color) 14%, transparent);
    color: var(--primary-text-color);
    font: inherit;
    font-weight: 500;
    text-decoration: none;
    cursor: pointer;
  }
  button:hover:not(:disabled),
  .button:hover {
    background: color-mix(in srgb, var(--primary-color) 24%, transparent);
  }
  :focus-visible {
    outline: 2px solid var(--primary-color);
    outline-offset: 2px;
  }
  button:disabled {
    opacity: 0.5;
    cursor: default;
  }
  .primary,
  button.primary:hover:not(:disabled) {
    background: var(--primary-color);
    color: var(--text-primary-color, #fff);
  }
  button.danger {
    background: color-mix(in srgb, var(--bad) 14%, transparent);
  }
  button.danger:hover:not(:disabled) {
    background: color-mix(in srgb, var(--bad) 26%, transparent);
  }
  button.text {
    background: none;
  }
  button.text.danger {
    color: var(--bad);
  }
  button.text:hover {
    background: color-mix(in srgb, var(--primary-color) 14%, transparent);
  }
  /* Looks like the links in a text */
  button.link,
  button.link:hover {
    min-height: 0;
    padding: 0;
    background: none;
    color: var(--primary-color);
    font: inherit;
    text-decoration: underline;
  }
  button.icon,
  a.icon {
    width: 44px;
    min-height: 44px;
    padding: 0;
    background: none;
    color: inherit;
  }
  .icons {
    display: contents;
  }
  .icon ha-icon {
    --mdc-icon-size: 24px;
  }

  .card {
    background: var(--ha-card-background, var(--card-background-color, #fff));
    border: var(--ha-card-border-width, 1px) solid var(--ha-card-border-color, var(--line));
    border-radius: var(--radius);
    box-shadow: var(--ha-card-box-shadow, none);
    overflow: hidden;
  }
  .heading {
    display: flex;
    align-items: center;
    gap: 16px;
    min-height: 56px;
    padding: 12px 16px 8px;
  }
  .hint {
    padding: 0 16px 16px;
    color: var(--secondary-text-color);
  }
  progress {
    display: block;
    width: calc(100% - 32px);
    height: 6px;
    margin: 0 16px 12px;
    accent-color: var(--primary-color);
  }
  .firmware {
    outline: 2px dashed transparent;
    outline-offset: -6px;
  }
  .firmware.dragging {
    outline-color: var(--primary-color);
    background: color-mix(in srgb, var(--primary-color) 10%, var(--card-background-color, #fff));
  }
  .firmware .hint b {
    font-weight: 500;
  }
  .progress {
    scroll-margin: calc(var(--header-height, 56px) + 12px) 0 12px;
  }
  .firmware .error,
  .progress .error {
    margin: 0 16px 16px;
    overflow-wrap: anywhere;
  }
  .notice {
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 12px;
    padding: 40px 24px;
    text-align: center;
  }
  .notice > ha-icon {
    --mdc-icon-size: 48px;
    color: var(--secondary-text-color);
  }
  .notice p {
    max-width: 44ch;
    color: var(--secondary-text-color);
  }
  .notice p a,
  .hint a,
  .alert a,
  .offer p a {
    color: var(--primary-color);
  }
  .loading {
    padding: 48px;
    color: var(--secondary-text-color);
    text-align: center;
  }
  .alert {
    display: flex;
    align-items: center;
    gap: 12px;
    padding: 12px 16px;
    border-radius: var(--radius);
    background: color-mix(in srgb, var(--tone) 14%, var(--card-background-color, #fff));
  }
  .alert ha-icon {
    color: var(--tone);
  }
  .alert.warn {
    --tone: var(--warn);
  }
  .alert.bad {
    --tone: var(--bad);
  }

  .badge {
    display: grid;
    place-items: center;
    width: 40px;
    height: 40px;
    flex: none;
    border-radius: 50%;
    background: color-mix(in srgb, var(--tone) 18%, transparent);
    color: var(--tone);
  }
  .badge ha-icon {
    --mdc-icon-size: 24px;
  }
  .tint {
    display: flex;
    color: var(--tone, var(--secondary-text-color));
  }
  .badge.warn,
  .tint.warn,
  .dot.warn {
    --tone: var(--warn);
  }
  .badge.idle,
  .dot.idle {
    --tone: var(--secondary-text-color);
  }
  .badge.good,
  .tint.good,
  .dot.good {
    --tone: var(--good);
  }
  .badge.bad,
  .tint.bad,
  .dot.bad {
    --tone: var(--bad);
  }
  .status {
    display: flex;
    align-items: center;
    gap: 6px;
    color: var(--secondary-text-color);
  }
  .dot {
    flex: none;
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--tone);
  }
  .pairing {
    display: flex;
    justify-content: flex-start;
    width: calc(100% - 32px);
    margin: 4px 16px 8px;
    text-align: left;
  }
  .time {
    margin-left: auto;
    font-variant-numeric: tabular-nums;
  }
  .facts {
    display: flex;
    flex-wrap: wrap;
    gap: 16px 24px;
    padding: 12px 16px 20px;
  }
  /* Each as wide as its text, and an equal share of what is left */
  .facts div {
    flex: 1 1 auto;
  }
  .facts.few {
    column-gap: 48px;
  }
  .facts.few div {
    flex-grow: 0;
  }
  dt {
    color: var(--secondary-text-color);
    font-size: 12px;
  }
  dd {
    overflow-wrap: anywhere;
    font-variant-numeric: tabular-nums;
  }

  .columns,
  .devices .row:has(.loss) {
    display: grid;
    grid-template-columns: minmax(0, 2.2fr) 1.2fr 1fr minmax(0, 1.1fr) 1.1fr;
    align-items: center;
    gap: 16px;
    padding: 0 16px;
  }
  .columns {
    border-bottom: 1px solid var(--line);
  }
  .sort,
  button.sort:hover:not(:disabled) {
    justify-content: flex-start;
    gap: 4px;
    min-height: 36px;
    padding: 0;
    border-radius: 4px;
    background: none;
    color: var(--secondary-text-color);
    font-size: 12px;
    white-space: nowrap;
  }
  .sort.active {
    color: var(--primary-text-color);
  }
  .sort ha-icon {
    --mdc-icon-size: 14px;
  }
  li + li {
    border-top: 1px solid var(--line);
  }
  .devices .row {
    min-height: 64px;
    color: inherit;
    font-variant-numeric: tabular-nums;
    text-decoration: none;
  }
  a.row:hover,
  button.entity:hover:not(:disabled) {
    background: color-mix(in srgb, var(--primary-text-color) 5%, transparent);
  }
  .row:focus-visible {
    outline-offset: -2px;
  }
  /* It only gets the focus so that Tab goes on from there */
  h1:focus-visible {
    outline: none;
  }
  .name strong,
  .name small {
    display: block;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
  .name .new {
    color: var(--primary-color);
  }
  .name strong {
    font-size: 15px;
    font-weight: 500;
  }
  .name small,
  .signal small,
  .battery small,
  .activity small,
  .unknown {
    color: var(--secondary-text-color);
    font-size: 12px;
  }
  .level,
  .battery,
  .seen {
    display: flex;
    align-items: center;
    gap: 6px;
    white-space: nowrap;
  }
  .battery {
    flex-wrap: wrap;
    row-gap: 0;
  }
  .battery small {
    flex-basis: 100%;
    font-weight: 400;
    white-space: normal;
  }
  .battery ha-icon,
  .seen ha-icon {
    --mdc-icon-size: 18px;
    color: var(--secondary-text-color);
  }
  .signal {
    min-width: 0;
  }
  .signal small {
    display: block;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
  .version {
    display: flex;
    align-items: center;
    gap: 16px;
    padding: 12px 16px;
    border-top: 1px solid var(--line);
  }
  .newer {
    display: flex;
    align-items: center;
    padding: 0 16px 12px 0;
  }
  .newer .hint {
    padding-bottom: 0;
  }
  .version .hint {
    padding: 0;
    font-size: 12px;
  }
  .name .bad {
    color: var(--bad);
  }
  .bars {
    display: inline-flex;
    align-items: flex-end;
    gap: 2px;
    height: 14px;
  }
  .bars i {
    width: 3px;
    border-radius: 1px;
    background: var(--line);
  }
  .bars i.on {
    background: var(--tone);
  }
  :is(.device, .bridge) > .buttons {
    padding: 0 8px 12px;
  }
  .reading {
    display: flex;
    align-items: baseline;
    justify-content: center;
    gap: 12px;
    font-size: 20px;
  }
  .reading strong {
    font-size: 32px;
    font-weight: 500;
  }
  .readings {
    display: flex;
    align-items: flex-end;
    gap: 2px;
    height: 72px;
    margin: 12px 0;
    border-bottom: 1px solid var(--line);
  }
  .readings i {
    flex: 0 1 calc(100% / 40 - 2px);
    border-radius: 2px 2px 0 0;
    background: var(--tone);
  }
  .bars.good,
  .readings .good {
    --tone: var(--good);
  }
  .bars.warn,
  .readings .warn {
    --tone: var(--warn);
  }
  .bars.bad,
  .readings .bad {
    --tone: var(--bad);
  }
  .unit {
    display: none;
  }
  /* Tinted text alone is hard to read in light mode, so problems are bold and marked */
  .loss.warn,
  .loss.bad,
  .battery.bad,
  .seen.warn,
  dd.warn,
  dd.bad {
    font-weight: 600;
  }
  .battery.bad ha-icon,
  .loss.bad::before,
  dd.bad::before {
    color: var(--bad);
  }
  .seen.warn ha-icon {
    color: var(--warn);
  }
  .loss.warn::before,
  .loss.bad::before,
  dd.warn::before,
  dd.bad::before {
    content: "";
    display: inline-block;
    width: 8px;
    height: 8px;
    margin-right: 6px;
    border-radius: 50%;
    background: var(--warn);
  }
  .loss.bad::before,
  dd.bad::before {
    background: var(--bad);
  }
  .tabs {
    display: flex;
    padding: 2px;
    border-radius: var(--ha-border-radius-pill, 9999px);
    background: color-mix(in srgb, var(--primary-text-color) 6%, transparent);
  }
  .tabs button {
    min-height: 36px;
    padding: 0 14px;
    font-size: 13px;
  }
  .tabs button:not([aria-pressed="true"]) {
    background: none;
    color: var(--secondary-text-color);
  }

  .problems .row,
  .activity .row,
  .tree .row,
  .root {
    display: flex;
    align-items: center;
    gap: 16px;
    padding: 8px 16px;
    color: inherit;
    text-decoration: none;
  }
  .problems .row {
    min-height: 64px;
    padding: 12px 16px;
  }
  .problems strong,
  .root strong {
    font-size: 15px;
    font-weight: 500;
  }
  .problems .line {
    display: block;
  }
  .problems .row > ha-icon {
    color: var(--secondary-text-color);
  }
  .problems .tint ha-icon,
  .root ha-icon {
    --mdc-icon-size: 24px;
  }

  /* The line from a parent ends at its last child */
  .tree {
    padding: 4px 0 12px;
    border-top: 1px solid var(--line);
  }
  .root {
    min-height: 48px;
  }
  .root small {
    color: var(--secondary-text-color);
  }
  .tree ul,
  .devices .tree ul {
    padding-left: 27px;
    border: 0;
  }
  .tree li {
    position: relative;
    border: 0;
  }
  .tree li::before,
  .tree li::after {
    content: "";
    position: absolute;
    left: 0;
    background: var(--tree-line);
  }
  .tree li::before {
    top: 0;
    bottom: 0;
    width: 2px;
  }
  .tree li:last-child::before {
    bottom: auto;
    height: 26px;
  }
  .tree li::after {
    top: 25px;
    width: 14px;
    height: 2px;
  }
  .devices .tree .row {
    min-height: 52px;
    padding-left: 24px;
    font-variant-numeric: tabular-nums;
  }
  .tree .way {
    color: var(--secondary-text-color);
  }
  .search {
    display: flex;
    align-items: center;
    gap: 8px;
    width: 220px;
    height: 40px;
    padding: 0 12px;
    border-radius: var(--ha-border-radius-pill, 9999px);
    background: color-mix(in srgb, var(--primary-text-color) 6%, transparent);
    color: var(--secondary-text-color);
  }
  .sort-by {
    display: none;
  }
  .search:focus-within,
  .sort-by:focus-within {
    outline: 2px solid var(--primary-color);
  }
  .search input {
    width: 100%;
    min-width: 0;
    border: 0;
    outline: none;
    background: none;
    color: var(--primary-text-color);
    font: inherit;
  }

  .values li:first-child,
  .requests li:first-child,
  .problems li:first-child,
  .activity li:first-child {
    border-top: 1px solid var(--line);
  }
  .log ol {
    max-height: 420px;
    margin: 0 16px 12px;
    padding: 8px 12px;
    overflow: auto;
    border: 1px solid var(--line);
    border-radius: 8px;
    list-style: none;
    font-family: var(--ha-font-family-code, monospace);
    font-size: 12px;
    line-height: 1.5;
    overflow-wrap: anywhere;
  }
  .log ol li {
    display: block;
    padding: 0;
    border: 0;
  }
  .log time {
    color: var(--secondary-text-color);
  }
  .log li[data-level="warning"] {
    /* Home Assistant's orange alone is too light to read on white */
    color: color-mix(in srgb, var(--warning-color, #ffa600) 50%, var(--primary-text-color));
  }
  .log small {
    display: block;
    color: var(--secondary-text-color);
    font-size: inherit;
  }
  .log li[data-level="error"] {
    color: var(--error-color, #b3261e);
  }
  .log li[data-level="debug"] {
    color: var(--secondary-text-color);
  }
  button.entity {
    justify-content: flex-start;
    gap: 16px;
    width: 100%;
    min-height: 52px;
    border-radius: 0;
    background: none;
    font-weight: 400;
    text-align: left;
  }
  .entity > ha-icon,
  .entity > ha-state-icon {
    --mdc-icon-size: 24px;
    color: var(--state-icon-color, var(--secondary-text-color));
  }
  .value {
    font-weight: 500;
    text-align: right;
  }
  .requests li {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 8px 16px;
    min-height: 56px;
    padding: 8px 16px;
  }
  .requests li .grow {
    flex: 1 1 240px;
    overflow-wrap: anywhere;
  }
  /* Its buttons are small enough to stay on the same line, unless it asks something */
  .requests li.link:not(.asks) .grow {
    flex-basis: 0;
  }
  /* What starts it, an arrow, and what it does */
  .rule {
    display: grid;
    grid-template-columns: minmax(0, 2fr) auto minmax(0, 3fr);
    align-items: center;
    gap: 4px 16px;
  }
  .side {
    display: flex;
    align-items: center;
    gap: 16px;
  }
  .side > ha-icon,
  .side > ha-state-icon,
  .side > .tint {
    --mdc-icon-size: 24px;
  }
  .rule ha-icon,
  .rule ha-state-icon {
    color: var(--state-icon-color, var(--secondary-text-color));
  }
  .rule .tint ha-icon {
    --mdc-icon-size: 24px;
    color: inherit;
  }
  .rule small {
    display: block;
    font-size: 13px;
  }
  .problem {
    grid-column: 1 / -1;
    padding-left: 40px;
  }
  .same {
    flex: 1 1 100%;
    flex-wrap: wrap;
  }
  .same > span:not(.answers) {
    flex: 1 1 200px;
  }
  .paused .side {
    opacity: 0.5;
  }
  .swatch {
    display: inline-block;
    width: 14px;
    height: 14px;
    border: 1px solid var(--divider-color);
    border-radius: 50%;
    vertical-align: -2px;
  }
  input.switch {
    appearance: none;
    position: relative;
    width: 36px;
    height: 20px;
    margin: 0 4px;
    flex: none;
    align-self: center;
    border-radius: 10px;
    background: color-mix(in srgb, var(--primary-text-color) 35%, transparent);
    cursor: pointer;
    transition: background 0.15s;
  }
  input.switch::after {
    content: "";
    position: absolute;
    top: 2px;
    left: 2px;
    width: 16px;
    height: 16px;
    border-radius: 50%;
    background: #fff;
    box-shadow: 0 1px 2px rgba(0, 0, 0, 0.4);
    transition: transform 0.15s;
  }
  input.switch:checked {
    background: var(--primary-color);
  }
  input.switch:checked::after {
    transform: translateX(16px);
  }
  @media (prefers-reduced-motion: reduce) {
    input.switch,
    input.switch::after {
      transition: none;
    }
  }
  .requests li > ha-icon,
  .requests small {
    color: var(--secondary-text-color);
  }
  .requests b {
    font-weight: 500;
  }
  .requests .hint {
    padding-top: 8px;
  }
  .answers {
    display: flex;
    gap: 8px;
    margin-left: auto;
  }
  /* Four of them, so that the text keeps its room */
  .link:not(.asks) .answers {
    gap: 0;
  }
  .activity .row {
    min-height: 44px;
  }
  .activity small {
    display: block;
  }
  time {
    color: var(--secondary-text-color);
  }
  time {
    flex: none;
    font-size: 12px;
    font-variant-numeric: tabular-nums;
  }
  .more {
    width: 100%;
    border-top: 1px solid var(--line);
    border-radius: 0;
  }

  /* As the button of Home Assistant that adds an integration */
  .fab {
    position: fixed;
    right: calc(16px + var(--safe-area-inset-right, 0px));
    bottom: calc(16px + var(--safe-area-inset-bottom, 0px));
    z-index: 1;
    gap: var(--ha-space-1, 4px);
    min-height: 48px;
    padding: 0 var(--ha-space-4, 16px) 0 var(--ha-space-2, 8px);
    box-shadow: var(--ha-box-shadow-l, 0 6px 12px -3px rgba(0, 0, 0, 0.12), 0 16px 32px -6px rgba(0, 0, 0, 0.2));
    font-size: var(--ha-font-size-l, 16px);
    line-height: 1;
  }
  .fab,
  .fab:hover:not(:disabled) {
    background: var(--primary-color);
    color: var(--text-primary-color, #fff);
  }
  .fab:hover:not(:disabled) {
    background: color-mix(in srgb, var(--primary-color), #000 20%);
  }
  .fab:disabled {
    opacity: 1;
    background: var(--disabled-color, #bdbdbd);
  }
  .fab ha-icon {
    --mdc-icon-size: 24px;
  }

  dialog {
    /* As wide as the dialogs of Home Assistant */
    width: min(580px, calc(100vw - 32px));
    max-height: calc(100dvh - 32px);
    padding: 0;
    border: 0;
    border-radius: var(--ha-dialog-border-radius, var(--ha-border-radius-3xl, 24px));
    background: var(--ha-dialog-surface-background, var(--card-background-color, #fff));
    color: inherit;
  }
  /* Safari puts the focus on the dialog itself */
  dialog:focus {
    outline: none;
  }
  dialog::backdrop {
    background: rgba(0, 0, 0, 0.5);
  }
  .sheet,
  .sheet form {
    display: flex;
    flex-direction: column;
    gap: 16px;
  }
  .sheet {
    padding: 24px;
  }
  .sheet h2 {
    font-size: 20px;
    font-weight: 400;
  }
  .sheet .hint {
    padding: 0;
  }
  .center {
    text-align: center;
  }
  .steps {
    padding-left: 20px;
    list-style: decimal;
  }
  .steps li {
    padding: 4px 0 4px 4px;
  }
  .steps li + li {
    border: 0;
  }
  summary {
    padding: 8px 0;
    cursor: pointer;
  }
  .field {
    display: block;
  }
  .field span {
    display: block;
    margin-bottom: 4px;
    color: var(--secondary-text-color);
    font-size: 12px;
  }
  .field input,
  .field textarea,
  .field select {
    width: 100%;
    height: 48px;
    padding: 0 12px;
    border: 1px solid var(--secondary-text-color);
    border-radius: var(--ha-border-radius-md, 8px);
    background: transparent;
    color: inherit;
    font: inherit;
    font-size: 16px;
  }
  .field input[type="file"] {
    padding: 10px 12px;
    font-size: 14px;
  }
  .field textarea {
    display: block;
    height: auto;
    padding: 12px;
    resize: vertical;
    font-size: 13px;
  }
  .field textarea,
  .sheet code {
    font-family: var(--ha-font-family-code, monospace);
  }
  .sheet a:not(.button) {
    color: var(--primary-color);
  }
  .names {
    padding-left: 20px;
    list-style: disc;
    overflow-wrap: anywhere;
  }
  .names li {
    border: none;
  }
  .setting {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
    margin-top: 16px;
  }
  .offer {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 16px;
    padding: 0 16px 16px;
  }
  .check {
    display: flex;
    align-items: flex-start;
    gap: 12px;
    margin-top: 16px;
  }
  .check input {
    width: 20px;
    height: 20px;
    margin: 0;
    flex: none;
    accent-color: var(--primary-color);
  }
  .offer .secondary,
  .check .secondary,
  .setting .secondary {
    display: block;
    color: var(--secondary-text-color);
  }
  /* Safari draws its own arrow at the edge, whatever the padding is */
  .field select {
    padding-right: 40px;
    appearance: none;
    background-image:
      linear-gradient(45deg, transparent 50%, currentColor 50%),
      linear-gradient(-45deg, transparent 50%, currentColor 50%);
    background-position:
      right 20px center,
      right 15px center;
    background-size: 5px 5px;
    background-repeat: no-repeat;
  }
  .field option,
  .field optgroup {
    background: var(--card-background-color, #fff);
  }
  .legend {
    display: block;
    margin-bottom: 4px;
    color: var(--secondary-text-color);
    font-size: 12px;
  }
  /* A list to tick, which scrolls if it is long */
  .picks {
    max-height: 244px;
    overflow-y: auto;
    border: 1px solid var(--secondary-text-color);
    border-radius: var(--ha-border-radius-md, 8px);
  }
  .pick {
    display: flex;
    align-items: center;
    gap: 12px;
    min-height: 44px;
    padding: 4px 12px;
    font-size: 16px;
    cursor: pointer;
  }
  .choice {
    display: flex;
    align-items: center;
  }
  .choice + .choice {
    border-top: 1px solid var(--line);
  }
  .pick input {
    width: 20px;
    height: 20px;
    margin: 0;
    flex: none;
    accent-color: var(--primary-color);
  }
  .pick ha-icon,
  .pick ha-state-icon {
    color: var(--state-icon-color, var(--secondary-text-color));
  }
  .pick:has(input:disabled) {
    color: var(--disabled-text-color, var(--secondary-text-color));
    cursor: default;
  }
  .pick:has(:focus-visible) {
    outline: 2px solid var(--primary-color);
    outline-offset: -2px;
  }
  .pick input:focus-visible {
    outline: none;
  }
  .picks + .hint {
    margin-top: 8px;
  }
  /* Waits for the button that somebody presses */
  .listen {
    padding: 12px;
    border-radius: var(--ha-border-radius-md, 8px);
    background: color-mix(in srgb, var(--primary-color) 8%, transparent);
  }
  .listen:focus {
    outline: none;
  }
  .listen p:first-child,
  .listen li {
    display: flex;
    align-items: center;
    gap: 12px;
  }
  .listen p:first-child ha-icon {
    color: var(--primary-color);
  }
  .listen .hint {
    margin-top: 4px;
  }
  .listen ul {
    margin: 0;
    padding: 0;
    list-style: none;
  }
  .listen li {
    margin-top: 8px;
    padding-top: 8px;
    border-top: 1px solid var(--line);
    overflow-wrap: anywhere;
  }
  .listen b {
    font-weight: 500;
  }
  .listen li ha-icon,
  .listen li ha-state-icon,
  .listen small {
    color: var(--secondary-text-color);
  }
  .listen small {
    display: block;
  }
  .chips {
    display: flex;
    flex-wrap: wrap;
    gap: 8px;
  }
  .chips button {
    min-height: 36px;
    padding: 0 14px;
    border: 1px solid var(--secondary-text-color);
    background: none;
  }
  .chips button[aria-pressed="true"] {
    border-color: var(--primary-color);
    background: color-mix(in srgb, var(--primary-color) 20%, transparent);
  }
  .pair {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 12px;
  }
  .error {
    padding: 12px 16px;
    border-radius: var(--ha-border-radius-md, 8px);
    background: color-mix(in srgb, var(--bad) 14%, transparent);
  }
  :is(.buttons, .setting, .offer) :is(button, .button) {
    white-space: nowrap;
  }
  .buttons {
    display: flex;
    flex-wrap: wrap;
    justify-content: flex-end;
    gap: 8px;
  }
  .ring {
    position: relative;
    display: grid;
    place-items: center;
    width: 144px;
    height: 144px;
    margin: 8px auto;
    font-size: 32px;
    font-variant-numeric: tabular-nums;
  }
  .ring::before {
    content: "";
    position: absolute;
    inset: 0;
    border-radius: 50%;
    background: conic-gradient(var(--primary-color) var(--share), var(--line) 0);
    mask: radial-gradient(closest-side, transparent calc(100% - 9px), #000 calc(100% - 8px));
  }
  .success {
    text-align: center;
  }
  .success ha-icon {
    --mdc-icon-size: 72px;
    color: var(--good);
  }

  @media (max-width: 700px) {
    /* The button goes below the text */
    .bridge .offer {
      flex-wrap: wrap;
      justify-content: flex-end;
      gap: 12px;
    }
    .bridge .offer p {
      flex: 1 1 100%;
    }
    main {
      gap: 12px;
      padding: 12px 12px 96px;
    }
    .columns {
      display: none;
    }
    .devices .heading,
    .firmware .heading {
      flex-wrap: wrap;
      gap: 8px;
    }
    /* What it does goes below what starts it */
    .rule {
      grid-template-columns: minmax(0, 1fr);
      gap: 10px;
    }
    .rule > ha-icon {
      display: none;
    }
    /* The text needs the whole width, so the switch and the buttons go below it */
    .requests li.link:not(.asks) {
      row-gap: 0;
    }
    .requests li.link:not(.asks) .grow {
      flex-basis: 100%;
    }
    .firmware h2 {
      flex-basis: 100%;
    }
    /* Search and sorting get a line of their own */
    .devices .heading:has(.search)::before {
      content: "";
      order: 1;
      flex-basis: 100%;
    }
    .search,
    .sort-by {
      order: 2;
      flex: 1 1 0;
      width: auto;
      min-width: 0;
    }
    .sort-by {
      display: flex;
      align-items: center;
      gap: 8px;
      height: 40px;
      padding: 0 12px;
      border-radius: var(--ha-border-radius-pill, 9999px);
      background: color-mix(in srgb, var(--primary-text-color) 6%, transparent);
      color: var(--secondary-text-color);
    }
    .sort-by select {
      width: 100%;
      min-width: 0;
      border: 0;
      outline: none;
      background: none;
      color: var(--primary-text-color);
      font: inherit;
    }
    .sort-by option {
      background: var(--card-background-color, #fff);
    }
    .devices ul {
      border-top: 1px solid var(--line);
    }
    .devices li > .row:has(.loss) {
      grid-template-columns: auto auto auto 1fr;
      grid-template-areas: "name name name seen" "signal loss battery battery";
      gap: 6px 16px;
      padding: 12px 16px;
    }
    .name {
      grid-area: name;
      min-width: 0;
    }
    .seen {
      grid-area: seen;
      justify-content: flex-end;
      color: var(--secondary-text-color);
      font-size: 12px;
    }
    .signal {
      grid-area: signal;
      min-width: max-content;
    }
    .signal small {
      max-width: 120px;
    }
    .loss {
      grid-area: loss;
      white-space: nowrap;
    }
    .battery {
      grid-area: battery;
    }
    .unit {
      display: inline;
    }
    .facts {
      display: grid;
      grid-template-columns: 1fr 1fr;
    }
    .icons {
      display: flex;
    }
  }
  @media (max-width: 420px) {
    /* Three icons leave no room for the text beside them */
    .device .heading {
      flex-wrap: wrap;
      row-gap: 0;
    }
    .device .heading .grow {
      flex-basis: 60%;
    }
    .device .icons {
      flex-basis: 100%;
      justify-content: flex-end;
    }
  }
  @media (max-width: 350px) {
    .unit {
      display: none;
    }
  }
`;
