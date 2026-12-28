"""Fills in the templates that a device sends with a call.

A template is a small program, and this one comes from a device. So it knows only the variables of
the device and what changes a text or a number. It has no loops, and nothing in it gets long.
"""

import ast
from collections.abc import Callable
from functools import wraps
import re
from typing import Any, override

from homeassistant.exceptions import TemplateError
from homeassistant.helpers.template import TemplateEnvironment
from homeassistant.util import dt as dt_util
from jinja2 import Environment, nodes
from jinja2.nodes import EvalContext
from jinja2.runtime import Context

MAX_LENGTH = 4096  # of every text and list on the way
MAX_NUMBER = 1_000_000  # beside the value of a filter, such as how many digits to keep

NODES = (
    *(nodes.Template, nodes.Output, nodes.TemplateData, nodes.If, nodes.CondExpr),
    *(nodes.Const, nodes.Name, nodes.List, nodes.Tuple, nodes.Dict, nodes.Pair, nodes.Keyword),
    *(nodes.Getitem, nodes.Getattr, nodes.Slice, nodes.Call, nodes.Filter, nodes.Test),
    *(nodes.Add, nodes.Sub, nodes.Mul, nodes.Div, nodes.FloorDiv, nodes.Mod, nodes.Concat),
    *(nodes.Neg, nodes.Pos, nodes.Not, nodes.And, nodes.Or, nodes.Compare, nodes.Operand),
)
FILTERS = {
    *("abs", "add", "bool", "capitalize", "count", "d", "default", "first", "float", "iif", "int"),
    *("is_defined", "is_number", "join", "last", "length", "lower", "max", "min", "multiply"),
    *("ordinal", "replace", "round", "slugify", "string", "title", "trim", "truncate", "upper"),
    *("log", "sqrt", "timestamp_custom", "timestamp_local", "timestamp_utc"),
}
FUNCTIONS = {
    *("bool", "float", "iif", "int", "is_number", "log", "max", "min", "now", "sqrt", "utcnow"),
}
TESTS = {
    *("defined", "undefined", "none", "true", "false", "boolean", "number", "integer", "float"),
    *("string", "odd", "even", "divisibleby", "in", "is_number"),
    *("eq", "ne", "lt", "le", "gt", "ge", "==", "!=", "<", "<=", ">", ">="),
    *("equalto", "lessthan", "greaterthan"),
}
METHODS = {
    *("capitalize", "endswith", "lower", "lstrip", "rstrip", "split", "startswith", "strip"),
    *("isoformat", "strftime", "title", "upper"),
}
PASSED_BY_JINJA = (Context, EvalContext, Environment)
# As Home Assistant decides if a result is a number. "007" stays a text.
NUMERIC = re.compile(r"[+-]?(?!0\d)\d*(?:\.\d*)?")


def _check(value: Any) -> Any:
    if isinstance(value, str | list | tuple | dict) and len(value) > MAX_LENGTH:
        raise TemplateError("The template makes a text that is too long")
    return value


def _bounded(function: Callable[..., Any]) -> Callable[..., Any]:
    @wraps(function)  # which also keeps the mark that jinja has on some of them
    def bounded(*args: Any, **kwargs: Any) -> Any:
        values = [arg for arg in args if not isinstance(arg, PASSED_BY_JINJA)]
        for value in (*values, *kwargs.values()):
            _check(value)
        for value in (*values[1:], *kwargs.values()):
            if isinstance(value, int) and abs(value) > MAX_NUMBER:
                raise TemplateError("The template has a number that is too big")
        return _check(function(*args, **kwargs))

    return bounded


class _Environment(TemplateEnvironment):
    """What a template of a device can use."""

    intercepted_binops = frozenset({"*", "%"})

    def __init__(self) -> None:
        super().__init__(None, limited=True)
        self.filters = {k: _bounded(v) for k, v in self.filters.items() if k in FILTERS}
        self.tests = {k: v for k, v in self.tests.items() if k in TESTS}
        self.globals = {k: _bounded(v) for k, v in self.globals.items() if k in FUNCTIONS}
        self.globals |= {"now": dt_util.now, "utcnow": dt_util.utcnow}

    @override
    def call_binop(self, context: Context, operator: str, left: Any, right: Any) -> Any:
        """Calculate with numbers only, because the same signs also repeat and format a text."""
        if not isinstance(left, int | float) or not isinstance(right, int | float):
            raise TemplateError(f"A template of a device takes only numbers for {operator}")
        return super().call_binop(context, operator, left, right)


def _check_nodes(node: nodes.Node) -> None:
    if not isinstance(node, NODES):
        raise TemplateError(f"A template of a device can't have {type(node).__name__}")
    if isinstance(node, nodes.Call):
        called = node.node
        if not (
            (isinstance(called, nodes.Name) and called.name in FUNCTIONS)
            or (isinstance(called, nodes.Getattr) and called.attr in METHODS)
        ):
            raise TemplateError("A template of a device can't call that")
    for child in node.iter_child_nodes():
        _check_nodes(child)


def _value(text: str) -> Any:
    """Return a number, a list and the like for a text that is one, as Home Assistant does it."""
    try:
        value = ast.literal_eval(text)
    except ValueError, TypeError, SyntaxError, MemoryError, RecursionError:
        return text
    if isinstance(value, bool) or value is None or isinstance(value, dict | list | tuple | set):
        return value
    return value if isinstance(value, int | float) and NUMERIC.fullmatch(text) else text


def render(text: str, variables: dict[str, Any]) -> Any:
    """Return the result of a template. Raises TemplateError."""
    _check(text)
    environment = _Environment()
    try:
        _check_nodes(environment.parse(text))
        result = environment.from_string(text).render(variables)
    except TemplateError:
        raise
    except Exception as err:
        raise TemplateError(err) from err
    return _value(_check(result.strip()))
