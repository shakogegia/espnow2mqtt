"""Tells people about lasting problems outside of the page, under Settings > Repairs."""

from dataclasses import dataclass, field

from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import issue_registry as ir

from .const import DOMAIN
from .markdown import as_text


@dataclass(frozen=True)
class Problem:
    """A problem that a person has to solve. The key is also the one of its text."""

    key: str
    subject: str  # what has it, in a form that stays the same
    path: str = ""  # behind the address of the page
    name: str = ""  # {name} in the title, and {name_in_text} in the description, which is Markdown
    fix: dict[str, str] = field(default_factory=dict)  # what repairs.py needs, if it can solve it


class Problems:
    """Keeps the list in Home Assistant the same as the one of the hub."""

    def __init__(self, hass: HomeAssistant) -> None:
        """Start with nothing. Home Assistant forgets these issues when it stops."""
        self._hass = hass
        self._shown: dict[str, Problem] = {}

    @callback
    def async_show(self, problems: list[Problem]) -> None:
        """Show these problems and no others."""
        wanted = {f"{p.key}_{p.subject}": p for p in problems}
        for ident in self._shown.keys() - wanted.keys():
            ir.async_delete_issue(self._hass, DOMAIN, ident)
        for ident, problem in wanted.items():
            if self._shown.get(ident) != problem:
                ir.async_create_issue(
                    self._hass,
                    DOMAIN,
                    ident,
                    is_fixable=bool(problem.fix),
                    data=dict(problem.fix) or None,
                    learn_more_url=None
                    if problem.fix
                    else f"homeassistant://{DOMAIN}{problem.path}",
                    severity=ir.IssueSeverity.WARNING,
                    translation_key=problem.key,
                    translation_placeholders={
                        "name": problem.name,
                        "name_in_text": as_text(problem.name),
                    }
                    if problem.name
                    else None,
                )
        self._shown = wanted
