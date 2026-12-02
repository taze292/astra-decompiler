# Website

The site has three parts: a landing page, the documentation, and an in-browser decompiler that runs Astra as WebAssembly. It needs Python 3.11+ (no third-party packages) and Emscripten.

## Local preview

```powershell
python site/build_wasm.py --emsdk C:\path\to\emsdk
python site/build.py
python -m http.server 8000 --directory artifacts/pages
```

Open `http://localhost:8000`. Rerun `build_wasm.py` after changing the C++ sources, and `build.py` after changing the site or docs. Generated pages, WebAssembly output, and font caches belong under the ignored `artifacts/` folder.

`build_wasm.py` finds `em++` on `PATH`, or under `--emsdk`. The first `build.py` run downloads Satoshi from the official Fontshare package and caches it in `artifacts/site-fonts/`. JetBrains Mono is bundled with its OFL notice. The generated site serves all fonts locally.

## Content

Only the six guides in `PUBLIC_DOCUMENTS` are published. Source Markdown stays readable on GitHub. Old routes are removed when rebuilding.

| Source | Purpose |
| --- | --- |
| `landing.html` | Wordmark, the three main links, and the Discord link |
| `decompile.html`, `decompile.js` | Drop-a-file decompiler. Files are read in the browser and never uploaded |
| `wasm/Bindings.cpp` | JavaScript bindings for `decompile` and `disassemble` |
| `../docs/` | Installation, customization, integrations, options, and building |
| `styles.css` | Light and dark themes, code colors, layout, and motion |
| `app.js` | Luau highlighting, copy buttons, the mobile menu, and the "On this page" tracker |
| `assets/` | Astra logo, official Luau logo, icons, fonts, and notices |

Pages follow the system light or dark setting. Visitors who prefer reduced motion get no entrance or background animation. Without JavaScript, the landing page and docs still work in full.

The decompiler needs WebAssembly exception handling, which current Chrome, Edge, Firefox, and Safari all support.

## Checks and GitHub Pages

Every build validates local links, heading anchors, SVG symbols, and repository file references. All site links are relative so project Pages subpaths work.

The **Astra documentation** workflow installs Emscripten, builds the WebAssembly decompiler and the site for pull requests, and deploys the default branch. For a new repository, choose **GitHub Actions** in **Settings > Pages**, then run the workflow.

The build gets repository identity and source-link revisions from GitHub Actions. To override them locally:

```powershell
python site/build.py --repository YourName/astra-decompiler --ref main
```

Commit the sources and licenses. Generated HTML, WebAssembly output, and Fontshare font binaries stay out of Git.
