"""The templates that a device sends, which know nothing but its variables."""

from homeassistant.exceptions import TemplateError
from homeassistant.helpers.template import TemplateEnvironment
import pytest

from custom_components.espnow2mqtt.device_templates import (
    FILTERS,
    FUNCTIONS,
    MAX_LENGTH,
    TESTS,
    _Environment,
    render,
)

VARIABLES = {"humidity": 45.26, "room": "hall", "level": 3, "on": True, "names": ["a", "b"]}


@pytest.mark.parametrize(
    ("template", "result"),
    [
        ("It is {{ humidity | round(1) }} % in the {{ room }}", "It is 45.3 % in the hall"),
        ("{{ level }}", 3),
        ("{{ humidity | float | round }}", 45),
        ("{{ level * 2 + 1 }}", 7),
        ("{{ level % 2 }}", 1),
        ("[{{ level }}, 0, 255]", [3, 0, 255]),
        ("{{ {'red': [255, 0, 0]}['red'] }}", [255, 0, 0]),
        ("{% if on %}open{% else %}closed{% endif %}", "open"),
        ("{{ 'open' if on and level > 2 else 'closed' }}", "open"),
        ("{{ on | iif('yes', 'no') }}", "yes"),
        ("{{ room.split('a')[1].upper() ~ '!' }}", "LL!"),
        ("{{ missing | default('x') }}", "x"),
        ("{{ 'x' if missing is defined else names | join('-') }}", "a-b"),
        ("{{ room | replace('h', 'b') | title }}", "Ball"),
        ("{{ 0 | timestamp_custom('%Y', false) }}", 1970),
        ("{{ now().year > 2025 and utcnow().strftime('%Y') | int > 2025 }}", True),
        ("{{ on }}", True),
        ("007", "007"),
        ("1e3", "1e3"),
        ("'quoted'", "'quoted'"),
        ("just text", "just text"),
    ],
)
def test_what_a_template_can_do(template, result):
    value = render(template, VARIABLES)
    assert value == result
    assert type(value) is type(result)


def test_a_template_has_only_what_is_on_the_list(hass):
    """Also what a later version of Home Assistant adds has to be put on the list first."""
    theirs = TemplateEnvironment(hass, limited=True)
    ours = _Environment()
    assert set(ours.filters) == FILTERS
    assert set(ours.tests) == TESTS
    assert set(ours.globals) == FUNCTIONS
    for name in set(theirs.filters) - FILTERS:
        with pytest.raises(TemplateError):
            render(f"{{{{ room | {name} }}}}", VARIABLES)
    for name in set(theirs.globals) - FUNCTIONS:
        with pytest.raises(TemplateError):
            render(f"{{{{ {name}(room) }}}}", VARIABLES)


@pytest.mark.parametrize(
    "template",
    [
        "{% for name in names %}{{ name }}{% endfor %}",
        "{% set a = room %}{{ a }}",
        "{% macro a() %}{% endmacro %}{{ a() }}",
        "{% import 'tools.jinja' as tools %}",
        "{{ level ** 2 }}",
        "{{ room * 2 }}",
        "{{ names * 2 }}",
        "{{ '%d' % level }}",
        "{{ room.__class__ }}{{ room.__class__.__mro__ }}",
        "{{ room.format() }}",
        "{{ room.center(9) }}",
        "{{ level | round(1000001) }}",
        "{{ (room | replace('h', long)) | replace('a', long) }}",
        "{{ 1 / 0 }}",
        "{{ open",
        "a" * (MAX_LENGTH + 1),
    ],
)
def test_what_a_template_can_not_do(template):
    with pytest.raises(TemplateError):
        render(template, VARIABLES | {"long": "x" * MAX_LENGTH})
