"""What Home Assistant does itself about a problem, after a person has agreed."""

from typing import override

from homeassistant.components.repairs import ConfirmRepairFlow, RepairsFlow, RepairsFlowResult
from homeassistant.core import HomeAssistant

from .esphome_bridge import leftover_entry


class RemoveLeftover(ConfirmRepairFlow):
    """Removes the entry in ESPHome's integration of a bridge that is on a USB cable now."""

    def __init__(self, mac: str) -> None:
        """Take the address of the bridge."""
        self._mac = mac

    @override
    async def async_step_confirm(
        self, user_input: dict[str, str] | None = None
    ) -> RepairsFlowResult:
        # Not one that works again by now
        if user_input is not None and (old := leftover_entry(self.hass, self._mac)):
            await self.hass.config_entries.async_remove(old.entry_id)
        return await super().async_step_confirm(user_input)


async def async_create_fix_flow(
    hass: HomeAssistant, issue_id: str, data: dict[str, str | int | float | None] | None
) -> RepairsFlow:
    """Return the dialog for the only problem that has one."""
    assert data
    return RemoveLeftover(str(data["mac"]))
