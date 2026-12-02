// In-browser decompiler: Astra compiled to WebAssembly (site/build_wasm.py).
// Files are read locally and never uploaded.
import createAstra from "./astra.js?v=@@VERSION@@";

const $ = (Id) => document.getElementById(Id);
const Drop = $("drop"), Input = $("file"), Status = $("status"), Result = $("result");
const Buttons = [$("decompile"), $("disassemble")];
const Privacy = "Runs entirely in your browser. Files never leave your device.";
let Astra = null, Bytes = null, Name = "output";

function Options() {
    // Applied in order by Astra::ApplyOption; keys match docs/OPTIONS.md.
    return {
        encoding: $("encoding").value,
        naming: $("naming").value,
        casing: $("casing").value,
        metadata: String($("metadata").checked),
    };
}

function Show(Text, Stats, IsError = false) {
    const Output = $("output");
    Output.textContent = Text;
    // Very large outputs stay plain text so the page stays responsive.
    if (Text.length < 400000 && window.AstraHighlight) window.AstraHighlight(Output);
    $("stats").textContent = Stats;
    $("stats").classList.toggle("error", IsError);
    $("copy").disabled = $("save").disabled = !Text;
    Result.classList.add("shown");
}

function Run(Assembly) {
    if (!Astra) return;
    if (!Bytes) {
        Status.textContent = "Choose a bytecode file first.";
        Drop.animate([{ transform: "translateX(0)" }, { transform: "translateX(-6px)" }, { transform: "translateX(6px)" }, { transform: "translateX(0)" }], { duration: 260, easing: "ease-out" });
        return;
    }
    const Started = performance.now();
    const Output = Assembly ? Astra.disassemble(Bytes, Options()) : Astra.decompile(Bytes, Options());
    if (!Output.ok) return Show("", Output.error, true);
    if (Assembly) return Show(Output.source, `Disassembly · ${(performance.now() - Started).toFixed(0)} ms`);
    const Functions = `${Output.functions} function${Output.functions === 1 ? "" : "s"}`;
    Show(Output.source, `Bytecode v${Output.bytecodeVersion} · ${Functions} · ${Output.encoding} encoding · ${Output.milliseconds.toFixed(0)} ms`);
}

async function Load(File) {
    if (File.size > 64 * 1024 * 1024) {
        Status.textContent = "That file is larger than the 64 MB limit.";
        return;
    }
    Bytes = new Uint8Array(await File.arrayBuffer());
    Name = File.name.replace(/\.[^.]+$/, "") || "output";
    $("file-chip").textContent = `${File.name} · ${Bytes.length.toLocaleString()} bytes`;
    Drop.classList.add("has-file");
    Run(false);
}

Input.addEventListener("change", () => Input.files[0] && Load(Input.files[0]));
for (const Event of ["dragenter", "dragover"]) Drop.addEventListener(Event, (E) => { E.preventDefault(); Drop.classList.add("over"); });
for (const Event of ["dragleave", "drop"]) Drop.addEventListener(Event, () => Drop.classList.remove("over"));
Drop.addEventListener("drop", (E) => { E.preventDefault(); if (E.dataTransfer.files[0]) Load(E.dataTransfer.files[0]); });
$("decompile").addEventListener("click", () => Run(false));
$("disassemble").addEventListener("click", () => Run(true));
for (const Id of ["encoding", "naming", "casing", "metadata"]) $(Id).addEventListener("change", () => Bytes && Run(false));

$("copy").addEventListener("click", async () => {
    await navigator.clipboard.writeText($("output").textContent);
    $("copy").textContent = "Copied";
    setTimeout(() => ($("copy").textContent = "Copy"), 1400);
});
$("save").addEventListener("click", () => {
    const Link = document.createElement("a");
    Link.href = URL.createObjectURL(new Blob([$("output").textContent], { type: "text/plain" }));
    Link.download = `${Name}.luau`;
    Link.click();
    setTimeout(() => URL.revokeObjectURL(Link.href), 1000);
});

createAstra()
    .then((Module) => {
        Astra = Module;
        Buttons.forEach((Button) => (Button.disabled = false));
        Status.textContent = Privacy;
    })
    .catch(() => (Status.textContent = "The decompiler could not load in this browser. It needs WebAssembly exception support (current Chrome, Edge, Firefox, or Safari)."));
