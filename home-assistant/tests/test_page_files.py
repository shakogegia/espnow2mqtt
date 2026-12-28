"""The files of the ESP-NOW page, which a browser loads as they are.

There is no build step, so nothing looks at an import before a browser does, and nothing looks
at a name before the line that uses it runs.
"""

from pathlib import Path
import re

from custom_components.espnow2mqtt import panel

FILES = panel.FILES
IMPORT = re.compile(r'^import \{([^}]*)\} from "\./([\w.-]+)";$', re.MULTILINE)
EXPORT = re.compile(r"^export (?:const|function) ([\w$]+)", re.MULTILINE)
EXPORT_LIST = re.compile(r"export\{([^}]*)\}")


def imports(file: Path) -> dict[str, set[str]]:
    """Return the names that a file imports, by the file that they come from."""
    return {
        other: {name.strip() for name in names.split(",") if name.strip()}
        for names, other in IMPORT.findall(file.read_text())
    }


def exports(file: Path) -> set[str]:
    text = file.read_text()
    # The bundle of Lit has one list at its end, as "x as LitElement"
    listed = {
        name.split(" as ")[-1] for names in EXPORT_LIST.findall(text) for name in names.split(",")
    }
    return set(EXPORT.findall(text)) | listed


def uses(name: str, text: str) -> bool:
    return re.search(rf"(?<![\w$.]){re.escape(name)}(?![\w$])", text) is not None


def test_every_import_is_there():
    found = 0
    for file in FILES.glob("*.js"):
        text = file.read_text()
        # Every import has this form, so none is missed
        assert len(IMPORT.findall(text)) == len(re.findall(r"^import\b", text, re.MULTILINE)), (
            file.name
        )
        for other, names in imports(file).items():
            assert (FILES / other).is_file(), f"{file.name} imports {other}"
            assert names <= exports(FILES / other), f"{file.name} from {other}"
            found += 1
    assert found >= 4


def test_each_file_imports_the_words_that_it_uses():
    words = exports(FILES / "words.js")
    # Not the CSS, where a class can have the name of a word, and not the list of boards
    files = [
        file
        for file in FILES.glob("*.js")
        if file.name not in ("words.js", "lit.js", "styles.js", "boards.js")
    ]
    assert len(files) >= 3
    for file in files:
        code = IMPORT.sub("", file.read_text())
        imported = imports(file).get("words.js", set())
        used = {name for name in words if uses(name, code)}
        assert used - imported == set(), f"{file.name} uses them without an import"
        assert imported - used == set(), f"{file.name} imports them without a use"


def test_the_page_has_every_part():
    """A part is a file with one function that adds methods, and the page puts all of them together."""
    page = (FILES / panel.SCRIPT).read_text()
    listed = re.search(r"const PARTS = \[([^\]]*)\];", page)[1]
    names = {name.strip() for name in listed.split(",") if name.strip()}
    parts = {
        found[1]: file.name
        for file in FILES.glob("*.js")
        if (
            found := re.search(
                r"^export const (\w+) = \(Base\) => class extends Base \{$", file.read_text(), re.M
            )
        )
    }
    assert names == set(parts)
    assert len(names) >= 10
    for name, file in parts.items():
        assert imports(FILES / panel.SCRIPT)[file] == {name}


def test_lists_show_what_is_chosen():
    """After somebody has used a list, its attribute "selected" does nothing, but the property does."""
    for file in FILES.glob("*.js"):
        text = file.read_text()
        assert "?selected=" not in text and "?checked=" not in text, file.name
