// Shared behavior: Luau highlighting, copy buttons, the mobile menu, and the
// "On this page" tracker. Pages work without it; this only adds polish.
"use strict";

const Keywords = "and|break|continue|do|else|elseif|end|export|false|for|function|if|in|local|nil|not|or|repeat|return|then|true|type|until|while";
const TokenPattern = new RegExp(String.raw`(--\[(=*)\[[\s\S]*?\]\2\](?:--)?|--[^\n]*|\[(=*)\[[\s\S]*?\]\3\]|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|` + "`(?:\\\\.|[^`\\\\])*`" + String.raw`|\b(?:${Keywords})\b|\b\d+(?:\.\d+)?(?:e[+-]?\d+)?\b|\b0x[\da-fA-F_]+\b|\b[A-Za-z_]\w*(?=\s*\())`, "g");
const KeywordPattern = new RegExp(`^(?:${Keywords})$`);

// Tokenize displayed text without interpreting it as HTML.
window.AstraHighlight = function (Code) {
    const Text = Code.textContent;
    const Fragment = document.createDocumentFragment();
    let Offset = 0;
    for (const Match of Text.matchAll(TokenPattern)) {
        const Value = Match[0];
        Fragment.append(Text.slice(Offset, Match.index));
        const Span = document.createElement("span");
        Span.className = Value.startsWith("--") ? "token-comment"
            : /^["'`[]/.test(Value) ? "token-string"
            : /^\d/.test(Value) ? "token-number"
            : KeywordPattern.test(Value) ? "token-keyword"
            : "token-function";
        Span.textContent = Value;
        Fragment.append(Span);
        Offset = Match.index + Value.length;
    }
    Fragment.append(Text.slice(Offset));
    Code.replaceChildren(Fragment);
};

for (const Code of document.querySelectorAll(".doc pre code.language-luau, .doc pre code.language-lua")) window.AstraHighlight(Code);

for (const Block of document.querySelectorAll(".code-block")) {
    const Button = document.createElement("button");
    Button.type = "button";
    Button.className = "copy";
    Button.textContent = "Copy";
    Button.addEventListener("click", async () => {
        await navigator.clipboard.writeText(Block.querySelector("pre").textContent);
        Button.textContent = "Copied";
        setTimeout(() => (Button.textContent = "Copy"), 1400);
    });
    Block.append(Button);
}

const Menu = document.querySelector(".menu-toggle");
if (Menu) {
    const Close = () => { document.body.classList.remove("menu-open"); Menu.setAttribute("aria-expanded", "false"); };
    Menu.addEventListener("click", () => {
        const Open = document.body.classList.toggle("menu-open");
        Menu.setAttribute("aria-expanded", String(Open));
    });
    document.addEventListener("keydown", (Event) => Event.key === "Escape" && Close());
    for (const Link of document.querySelectorAll(".sidebar a")) Link.addEventListener("click", Close);
}

// Highlight the section currently in view in the table of contents.
const TocLinks = [...document.querySelectorAll(".toc a")];
if (TocLinks.length && "IntersectionObserver" in window) {
    const ById = new Map(TocLinks.map((Link) => [decodeURIComponent(Link.hash.slice(1)), Link]));
    const Visible = new Set();
    const Observer = new IntersectionObserver((Entries) => {
        for (const Entry of Entries) Entry.isIntersecting ? Visible.add(Entry.target.id) : Visible.delete(Entry.target.id);
        const Current = [...ById.keys()].find((Id) => Visible.has(Id));
        if (Current) TocLinks.forEach((Link) => Link.classList.toggle("active", Link === ById.get(Current)));
    }, { rootMargin: "-70px 0px -65% 0px" });
    for (const Id of ById.keys()) {
        const Heading = document.getElementById(Id);
        if (Heading) Observer.observe(Heading);
    }
}
