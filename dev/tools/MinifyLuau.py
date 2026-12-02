#!/usr/bin/env python3
"""Minify a Luau script for release.

Strips comments and whitespace, renames locals (most-used locals get the
shortest names, and names are reused across scopes that never overlap), and
pools repeated strings and standard globals into short locals.

Renaming is scope-aware: the script is parsed, every name is resolved to its
binding, and two bindings share a name only when their scopes never overlap.
Syntax this tool does not model (type annotations, interpolated strings,
attributes) is rejected instead of guessed at.

    python dev/tools/MinifyLuau.py tools/Decompile.luau -o Decompile.min.luau
"""

from __future__ import annotations

import argparse
from itertools import product
from pathlib import Path
import re
import string
import sys

KEYWORDS = {
    "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in",
    "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while",
}
# Contextual Luau words: legal local names, but never worth the ambiguity.
RESERVED = KEYWORDS | {"self", "continue", "type", "export", "typeof"}
OPERATORS = sorted([
    "...", "..=", "//=", "..", "==", "~=", "<=", ">=", "//", "::", "->", "+=", "-=", "*=", "/=", "%=", "^=",
    "+", "-", "*", "/", "%", "^", "#", "&", "~", "|", "<", ">", "=", "(", ")", "{", "}", "[", "]", ";", ":",
    ",", ".", "?", "@",
], key=len, reverse=True)
COMPOUND = {"+=", "-=", "*=", "/=", "//=", "%=", "^=", "..="}
UNARY = {"-", "not", "#"}
BINARY = {"+", "-", "*", "/", "//", "%", "^", "..", "==", "~=", "<", "<=", ">", ">=", "and", "or"}
# Standard library globals that are safe to read once at load time.
POOLED_GLOBALS = {
    "type", "typeof", "pcall", "tostring", "tonumber", "error", "select", "table", "math", "string",
    "coroutine", "task", "os", "game", "setmetatable", "getmetatable", "rawget", "rawequal",
}
NUMBER = re.compile(r"0[xX][0-9a-fA-F_]+|0[bB][01_]+|(?:\d[\d_]*(?:\.[\d_]*)?|\.\d[\d_]*)(?:[eE][+-]?\d+)?")
LONG_OPEN = re.compile(r"\[(=*)\[")
MAX_POOLED = 60


class Unsupported(Exception):
    pass


class Token:
    __slots__ = ("kind", "text", "binding", "is_global", "poolable")

    def __init__(self, kind: str, text: str):
        self.kind, self.text = kind, text
        self.binding = None
        self.is_global = False
        self.poolable = kind == "string"


class Binding:
    __slots__ = ("name", "start", "end", "uses", "fixed", "renamed")

    def __init__(self, name: str, start: int, fixed: bool = False):
        self.name, self.start, self.end, self.uses, self.fixed = name, start, start, 0, fixed
        self.renamed = name


def tokenize(source: str) -> list[Token]:
    tokens, i, n = [], 0, len(source)
    while i < n:
        c = source[i]
        if c in " \t\r\n\f\v":
            i += 1
        elif source.startswith("--", i):
            long = LONG_OPEN.match(source, i + 2)
            if long:
                close = source.find("]" + long[1] + "]", long.end())
                if close < 0:
                    raise Unsupported("unterminated long comment")
                i = close + len(long[1]) + 2
            else:
                newline = source.find("\n", i)
                i = n if newline < 0 else newline
        elif c == "[" and LONG_OPEN.match(source, i):
            long = LONG_OPEN.match(source, i)
            close = source.find("]" + long[1] + "]", long.end())
            if close < 0:
                raise Unsupported("unterminated long string")
            end = close + len(long[1]) + 2
            tokens.append(Token("string", source[i:end]))
            i = end
        elif c in "\"'":
            j = i + 1
            while True:
                if j >= n or source[j] == "\n":
                    raise Unsupported("unterminated string")
                if source[j] == "\\":
                    j += 2
                    continue
                j += 1
                if source[j - 1] == c:
                    break
            tokens.append(Token("string", source[i:j]))
            i = j
        elif c == "`":
            raise Unsupported("interpolated strings")
        elif c.isdigit() or (c == "." and i + 1 < n and source[i + 1].isdigit()):
            match = NUMBER.match(source, i)
            tokens.append(Token("number", match[0]))
            i = match.end()
        elif c.isalpha() or c == "_":
            j = i
            while j < n and (source[j].isalnum() or source[j] == "_"):
                j += 1
            word = source[i:j]
            tokens.append(Token("keyword" if word in KEYWORDS else "name", word))
            i = j
        else:
            for operator in OPERATORS:
                if source.startswith(operator, i):
                    tokens.append(Token("op", operator))
                    i += len(operator)
                    break
            else:
                raise Unsupported(f"unexpected character {c!r}")
    tokens.append(Token("eof", ""))
    return tokens


class Scope:
    def __init__(self, parent: "Scope | None"):
        self.parent, self.names, self.bindings = parent, {}, []


class Parser:
    def __init__(self, tokens: list[Token]):
        self.tokens, self.i = tokens, 0
        self.scope = Scope(None)
        self.bindings: list[Binding] = []
        self.statement_starts: set[int] = set()

    # Token helpers
    def peek(self, offset: int = 0) -> Token:
        return self.tokens[min(self.i + offset, len(self.tokens) - 1)]

    def check(self, text: str, offset: int = 0) -> bool:
        token = self.peek(offset)
        return token.kind in ("op", "keyword") and token.text == text

    def accept(self, text: str) -> bool:
        if self.check(text):
            self.i += 1
            return True
        return False

    def expect(self, text: str) -> None:
        if not self.accept(text):
            raise Unsupported(f"expected {text!r} near token {self.i} ({self.peek().text!r})")

    def name(self) -> int:
        if self.peek().kind != "name":
            raise Unsupported(f"expected a name near token {self.i} ({self.peek().text!r})")
        self.i += 1
        return self.i - 1

    def reject_annotation(self) -> None:
        if self.check(":") or self.check("::") or self.check("<"):
            raise Unsupported(f"type syntax near token {self.i}")

    # Scopes
    def open(self) -> None:
        self.scope = Scope(self.scope)

    def close(self) -> None:
        for binding in self.scope.bindings:
            binding.end = self.i
        self.scope = self.scope.parent

    def declare(self, index: int) -> None:
        token = self.tokens[index]
        binding = Binding(token.text, index)
        binding.uses = 1
        token.binding = binding
        self.scope.names[token.text] = binding
        self.scope.bindings.append(binding)
        self.bindings.append(binding)

    def reference(self, index: int) -> None:
        token, scope = self.tokens[index], self.scope
        while scope:
            binding = scope.names.get(token.text)
            if binding:
                binding.uses += 1
                token.binding = binding
                return
            scope = scope.parent
        token.is_global = True

    # Statements
    def chunk(self) -> None:
        self.block()
        if self.peek().kind != "eof":
            raise Unsupported(f"unexpected {self.peek().text!r} at token {self.i}")
        self.close()

    def block(self) -> None:
        while True:
            token = self.peek()
            if token.kind == "eof" or (token.kind == "keyword" and token.text in ("end", "else", "elseif", "until")):
                return
            if self.check("return"):
                self.statement_starts.add(self.i)
                self.i += 1
                if not (self.peek().kind == "eof" or self.check(";") or any(self.check(word) for word in ("end", "else", "elseif", "until"))):
                    self.expressions()
                self.accept(";")
                return
            self.statement()

    def scoped_block(self) -> None:
        self.open()
        self.block()
        self.close()

    def statement(self) -> None:
        self.statement_starts.add(self.i)
        token = self.peek()
        if self.accept(";") or self.accept("break"):
            return
        if self.accept("if"):
            self.expression()
            self.expect("then")
            self.scoped_block()
            while self.accept("elseif"):
                self.expression()
                self.expect("then")
                self.scoped_block()
            if self.accept("else"):
                self.scoped_block()
            self.expect("end")
        elif self.accept("while"):
            self.expression()
            self.expect("do")
            self.scoped_block()
            self.expect("end")
        elif self.accept("do"):
            self.scoped_block()
            self.expect("end")
        elif self.accept("for"):
            names = [self.name()]
            self.reject_annotation()
            if self.accept("="):
                self.expression()
                self.expect(",")
                self.expression()
                if self.accept(","):
                    self.expression()
            else:
                while self.accept(","):
                    names.append(self.name())
                    self.reject_annotation()
                self.expect("in")
                self.expressions()
            self.expect("do")
            self.open()
            for index in names:
                self.declare(index)
            self.block()
            self.close()
            self.expect("end")
        elif self.accept("repeat"):
            self.open()
            self.block()
            self.expect("until")
            self.expression()  # The condition sees the loop body's locals.
            self.close()
        elif self.accept("function"):
            self.reference(self.name())
            method = False
            while self.check(".") or self.check(":"):
                method = self.check(":")
                self.i += 1
                self.name()
                if method:
                    break
            self.function_body(method)
        elif self.accept("local"):
            if self.accept("function"):
                index = self.name()
                self.declare(index)
                self.function_body(False)
            else:
                names = [self.name()]
                self.reject_annotation()
                while self.accept(","):
                    names.append(self.name())
                    self.reject_annotation()
                if self.accept("="):
                    self.expressions()
                for index in names:
                    self.declare(index)
        elif token.kind == "name" and token.text == "continue" and self.peek(1).kind in ("keyword", "eof"):
            self.i += 1
        elif token.kind == "name" and token.text in ("type", "export") and self.peek(1).kind == "name":
            raise Unsupported("type declarations")
        else:
            self.suffixed()
            if self.check("=") or self.check(","):
                while self.accept(","):
                    self.suffixed()
                self.expect("=")
                self.expressions()
            elif self.peek().kind == "op" and self.peek().text in COMPOUND:
                self.i += 1
                self.expression()

    def function_body(self, method: bool) -> None:
        self.expect("(")
        self.open()
        if method:
            binding = Binding("self", self.i, fixed=True)
            self.scope.names["self"] = binding
            self.scope.bindings.append(binding)
        if not self.check(")"):
            while True:
                if self.accept("..."):
                    self.reject_annotation()
                    break
                self.declare(self.name())
                self.reject_annotation()
                if not self.accept(","):
                    break
        self.expect(")")
        self.reject_annotation()
        self.block()
        self.close()
        self.expect("end")

    # Expressions
    def expressions(self) -> None:
        self.expression()
        while self.accept(","):
            self.expression()

    def expression(self) -> None:
        while True:
            while any(self.check(op) for op in UNARY):
                self.i += 1
            self.simple()
            token = self.peek()
            if token.kind in ("op", "keyword") and token.text in BINARY:
                self.i += 1
                continue
            return

    def simple(self) -> None:
        token = self.peek()
        if token.kind in ("number", "string") or (token.kind == "keyword" and token.text in ("nil", "true", "false")) or self.check("..."):
            self.i += 1
        elif self.accept("function"):
            self.function_body(False)
        elif self.check("{"):
            self.table()
        elif self.accept("if"):
            self.expression()
            self.expect("then")
            self.expression()
            while self.accept("elseif"):
                self.expression()
                self.expect("then")
                self.expression()
            self.expect("else")
            self.expression()
        else:
            self.suffixed()
        if self.check("::"):
            raise Unsupported("type assertions")

    def suffixed(self) -> None:
        if self.peek().kind == "name":
            self.reference(self.name())
        elif self.accept("("):
            self.expression()
            self.expect(")")
        else:
            raise Unsupported(f"unexpected {self.peek().text!r} at token {self.i}")
        while True:
            if self.accept("."):
                self.name()
            elif self.accept("["):
                self.expression()
                self.expect("]")
            elif self.accept(":"):
                self.name()
                self.arguments()
            elif self.check("(") or self.check("{") or self.peek().kind == "string":
                self.arguments()
            else:
                return

    def arguments(self) -> None:
        if self.accept("("):
            if not self.check(")"):
                self.expressions()
            self.expect(")")
        elif self.check("{"):
            self.table()
        elif self.peek().kind == "string":
            self.peek().poolable = False  # f"text" cannot become f name
            self.i += 1
        else:
            raise Unsupported(f"expected call arguments at token {self.i}")

    def table(self) -> None:
        self.expect("{")
        while not self.check("}"):
            if self.accept("["):
                self.expression()
                self.expect("]")
                self.expect("=")
                self.expression()
            elif self.peek().kind == "name" and self.check("=", 1):
                self.i += 2
                self.expression()
            else:
                self.expression()
            if not (self.accept(",") or self.accept(";")):
                break
        self.expect("}")


def short_names():
    first = string.ascii_letters + "_"
    rest = first + string.digits
    yield from first
    for length in range(1, 4):
        for tail in product(rest, repeat=length):
            for head in first:
                yield head + "".join(tail)


def needs_space(previous: Token | None, text: str) -> bool:
    if previous is None or not text:
        return False
    a, b = previous.text[-1], text[0]
    word = lambda ch: ch.isalnum() or ch == "_"
    if word(a) and word(b):
        return True
    if previous.kind == "number" and (word(b) or b == "."):
        return True
    return (a == "-" and b == "-") or (a == "." and (b == "." or b.isdigit())) or (a == "[" and b in "[=")


def minify(source: str) -> str:
    tokens = tokenize(source)
    parser = Parser(tokens)
    parser.chunk()
    globals_used = {token.text for token in tokens if token.is_global}
    reserved = RESERVED | globals_used

    # Pool repeated strings and standard globals into locals declared up front.
    counts: dict[tuple[str, str], int] = {}
    for token in tokens:
        if (token.kind == "string" and token.poolable) or (token.is_global and token.text in POOLED_GLOBALS):
            key = ("string" if token.kind == "string" else "global", token.text)
            counts[key] = counts.get(key, 0) + 1
    savings = {key: count * (len(key[1]) - 2) - (len(key[1]) + 4) for key, count in counts.items()}
    pooled = sorted((key for key in counts if savings[key] > 0), key=lambda key: -savings[key])[:MAX_POOLED]
    pool: dict[tuple[str, str], Binding] = {}
    for key in pooled:
        binding = Binding(key[1], -1)
        binding.end, binding.uses = len(tokens) + 1, counts[key] + 1
        pool[key] = binding

    # Most-used bindings first; a name is shared only by bindings whose scopes never overlap.
    candidates = [binding for binding in parser.bindings if not binding.fixed] + list(pool.values())
    candidates.sort(key=lambda binding: -binding.uses)
    taken: dict[str, list[Binding]] = {}
    for binding in candidates:
        for name in short_names():
            if name in reserved:
                continue
            if all(other.end < binding.start or binding.end < other.start for other in taken.get(name, ())):
                binding.renamed = name
                taken.setdefault(name, []).append(binding)
                break

    output: list[str] = []
    previous: Token | None = None

    def emit(token: Token, text: str) -> None:
        nonlocal previous
        if needs_space(previous, text):
            output.append(" ")
        output.append(text)
        previous = Token(token.kind, text)

    if pool:
        emit(Token("keyword", "local"), "local")
        for position, binding in enumerate(pool.values()):
            if position:
                emit(Token("op", ","), ",")
            emit(Token("name", binding.renamed), binding.renamed)
        emit(Token("op", "="), "=")
        for position, (kind, text) in enumerate(pool):
            if position:
                emit(Token("op", ","), ",")
            emit(Token("string" if kind == "string" else "name", text), text)

    for index, token in enumerate(tokens[:-1]):
        text = token.text
        if token.binding is not None:
            text = token.binding.renamed
        elif token.is_global and ("global", text) in pool:
            text = pool[("global", text)].renamed
        elif token.kind == "string" and token.poolable and ("string", text) in pool:
            text = pool[("string", text)].renamed
        if index in parser.statement_starts and text == "(" and previous is not None:
            emit(Token("op", ";"), ";")
        emit(token, text)
    return "".join(output) + "\n"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input", type=Path)
    parser.add_argument("-o", "--output", type=Path, required=True)
    arguments = parser.parse_args()
    source = arguments.input.read_text(encoding="utf-8-sig")
    try:
        result = minify(source)
    except Unsupported as error:
        sys.exit(f"{arguments.input}: cannot minify safely: {error}")
    arguments.output.parent.mkdir(parents=True, exist_ok=True)
    arguments.output.write_text(result, encoding="utf-8", newline="\n")
    print(f"{arguments.input.name}: {len(source.encode()):,} -> {len(result.encode()):,} bytes")


if __name__ == "__main__":
    main()
