// The automations of Home Assistant that do the same as direct control, or that could move there.
// A part of the ESP-NOW page. espnow2mqtt-panel.js puts the parts together.

import { html, nothing } from "./lit.js";
import { icon } from "./words.js";

const MOVES = 3; // automations that could move to direct control, before "Show all"

// What a link does something to, and after what
export const placeOfLink = (l) => [l.source, l.trigger, l.when, l.target, l.control].join(" ");

// Two limits of the same sensor count as one, because both start on the way up or down
const actTogether = (a, b) => {
  const start = ({ when }) => (/^(above|below) /.test(when) ? when.slice(0, 5) : when);
  return placeOfLink({ ...a, when: start(a) }) === placeOfLink({ ...b, when: start(b) });
};
// Also with a time after which it is off again
const toggles = ({ command }) => /^TOGGLE\b/.test(command);

export const Automations = (Base) => class extends Base {
  // Automations that act on the same as one of these links, after the same thing. The bridge
  // and the automation then both act.
  _automationsLike(bridge, links) {
    return (bridge.automations ?? []).flatMap((automation) => {
      const same = links.filter(
        (link) =>
          !automation.hidden.includes(placeOfLink(link)) &&
          automation.links.some((other) => actTogether(link, other)),
      );
      const togglesTwice = same.some(
        (link) =>
          toggles(link) && automation.links.some((l) => toggles(l) && actTogether(link, l)),
      );
      return same.length ? [{ automation, same, togglesTwice }] : [];
    });
  }

  // Automations that the bridge could run instead, unless it already does something then
  _movable(device, bridge) {
    return (bridge?.automations ?? []).filter(
      ({ can_move: canMove, hidden, links }) =>
        canMove &&
        !hidden.includes("move") &&
        (!device || links.some((l) => [l.source, l.target].includes(device.mac))) &&
        !links.some((link) => bridge.links.some((other) => actTogether(link, other))),
    );
  }

  _renderMovable(device, bridge) {
    const movable = this._movable(device, bridge);
    if (!movable.length) return nothing;
    const shown = this._allMoves ? movable : movable.slice(0, MOVES);
    const move = ({ entity_id, name, links }) => {
      this._dialog = {
        ...this._linkDialog(device, bridge, links),
        links: undefined,
        moves: { entity_id, name },
      };
    };
    return html`<p class="hint">These automations could also work while Home Assistant is off:</p>
      <ul aria-label="Automations">
        ${shown.map((automation) => {
          const [link] = automation.links;
          const used = [
            this._entityName(link.source, link.trigger, device),
            ...automation.links.map((l) => this._entityName(l.target, l.control, device)),
          ];
          return html`<li>
            ${icon("robot")}
            <span class="grow">
              <b>${automation.name}</b><br />
              <small>It uses only ${used.slice(0, -1).join(", ")} and ${used.at(-1)}</small>
            </span>
            <span class="answers">
              <button
                class="text"
                @click=${() => this._hideAutomation(automation, ["move"], "Not offered any more")}
              >
                Not now
              </button>
              <button @click=${() => move(automation)}>Move to direct control</button>
            </span>
          </li>`;
        })}
      </ul>
      ${movable.length > shown.length
        ? html`<button class="text more" @click=${() => (this._allMoves = true)}>
            Show all ${movable.length}
          </button>`
        : nothing}`;
  }

  // Does something, says what it was, and can undo it
  async _doWithUndo(message, act, undo) {
    const run = async (action) => {
      try {
        await action();
        return true;
      } catch (error) {
        this._fire("hass-notification", { message: error.message });
        return false;
      }
    };
    if (!(await run(act))) return;
    this._fire("hass-notification", {
      message,
      duration: 8000,
      action: { text: "Undo", action: () => run(undo) },
    });
  }

  _hideAutomation({ entity_id }, abouts, message) {
    const hide = async (hidden) => {
      for (const about of abouts) await this._call("hide_automation", { entity_id, about, hidden });
    };
    return this._doWithUndo(message, () => hide(true), () => hide(false));
  }

  _turnAutomationOff({ entity_id, name }) {
    const turn = (to) => this.hass.callService("automation", `turn_${to}`, { entity_id });
    return this._doWithUndo(`${name} is turned off`, () => turn("off"), () => turn("on"));
  }

  _renderSameAutomation({ automation, same, togglesTwice }, canKeep) {
    return html`<div class="same alert warn">
      ${icon("robot")}
      <span>
        The automation <b>${automation.name}</b> also acts on
        ${same.map((l) => this._entityName(l.target, l.control)).join(" and ")} then.
        ${togglesTwice ? "What toggles twice stays as it was." : "Both act."}
      </span>
      <span class="answers">
        ${canKeep
          ? html`<button
              type="button"
              class="text"
              @click=${() =>
                this._hideAutomation(automation, same.map(placeOfLink), "Both stay as they are")}
            >
              Keep both
            </button>`
          : nothing}
        <button type="button" @click=${() => this._turnAutomationOff(automation)}>
          Turn the automation off
        </button>
      </span>
    </div>`;
  }
};
