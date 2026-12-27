"""Takes a firmware file from the page. It is too big for the websocket connection."""

from http import HTTPStatus

from aiohttp import web
from homeassistant.components.http import KEY_HASS, HomeAssistantView, require_admin
from homeassistant.exceptions import HomeAssistantError

from .const import DOMAIN
from .websocket import get_hub


class FirmwareUploadView(HomeAssistantView):
    """Installs the file that is the body of the request."""

    url = f"/api/{DOMAIN}/firmware/{{mac}}"
    name = f"api:{DOMAIN}:firmware"

    @require_admin
    async def post(self, request: web.Request, mac: str) -> web.Response:
        """Return when the bridge is about to send it to the device."""
        image = await request.read()
        try:
            await get_hub(request.app[KEY_HASS]).installs.async_update(mac, image)
        except HomeAssistantError as err:
            return self.json_message(str(err), HTTPStatus.BAD_REQUEST, err.translation_key)
        return self.json({})
