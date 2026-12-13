# Composia developer website

This Astro site builds static HTML from the surrounding Composia checkout. It runs on Linux, macOS and Windows with Node.js 22.23.4 or newer and npm. Node 24 was used for development. No Windows SDK or initialized vcpkg submodule is required for the website.

## Run locally

From the repository root, run

```sh
cd website
npm ci
npm run dev
```

Open the local URL printed by Astro. The homepage, documentation, interactive guide and API cheat sheet are at `/`, `/docs/introduction/`, `/guide/` and `/cheatsheet/`. Use Ctrl+K or Command+K to search. The browser downloads the section index when search opens.

## Validate and deploy

Run these commands in this directory.

```sh
npm run check
npm run build
npx playwright install chromium
npm test
npm run preview
```

The tests launch a separate preview on port 4391. They exercise both demos, reduced-motion playback, keyboard search, theme persistence, mobile navigation, all 45 lesson solutions, full-source editing, C++ downloads and the API cheat sheet. The suite also checks internal links and anchors, headings, metadata, redirects, static assets and narrow-screen overflow. Axe scans desktop and phone views in both themes, including search results, navigation drawers, multi-table documentation invalid lesson inputs, the lesson picker, full source and the cheat sheet.

## Publish with GitHub Pages

1. In [Settings → Pages](https://github.com/BehroozRezvani/Composia/settings/pages), choose **GitHub Actions** under **Build and deployment → Source**.
2. Push the commit containing [the publishing workflow](../.github/workflows/pages.yml) to `main`. If it is already on GitHub, open **Actions → Publish Composia website → Run workflow** and select `main`.
3. Open the URL shown by the deploy job. The default project URL is [behroozrezvani.github.io/Composia/](https://behroozrezvani.github.io/Composia/).

Each push to `main` rebuilds the site from the repository, checks types and runs the browser tests before publishing `website/dist`. GitHub supplies the Pages URL and deployment credentials. No separate publishing branch or personal token is required.

## Verify a deployment path locally

Set `SITE_URL` to the complete public URL, including any project path, for the build, tests and preview. For example, in Bash run

```sh
export SITE_URL=https://behroozrezvani.github.io/Composia/
npm run build
npm test
npm run preview
```

The URL determines the base path for internal links and assets, canonical links, Open Graph URLs and the sitemap. Unset it for local development at `/`. On other static hosts, serve `dist/` at the configured path with directory indexes and `404.html` as the error document. The site has no runtime server dependency or external font requests.

## Content and examples

- [Documentation assembly](src/lib/docs.ts) reads the repository README, Markdown guides, release notes, version manifests, examples and CMake options. [Getting started](src/lib/docs/start.md) and [best practices](src/lib/docs/practices.md) add project walkthroughs.
- [API excerpts](src/lib/docs/api.ts) are grouped using declarations from the public headers. When a declaration changes, check the corresponding markers and rebuild. Review the excerpts when adding new members. The source links show the original headers.
- [Section indexing](src/lib/sections.ts) and [Markdown rendering](src/lib/markdown.ts) share the same heading IDs. Only trusted repository content is rendered. Shiki runs at build time.
- The [API cheat sheet](src/lib/cheatsheet.ts) resolves short signature lists against the same public declarations used by the reference and links each header to a lesson. A missing signature fails the build.
- [Guide lessons](src/guide/lessons.ts) share editable values between the snippets and the complete downloadable programs. [Preview logic](src/guide/workspace.ts) models the relevant C++ operations. The GPU demonstration uses Canvas and CSS, with the animation code extracted from the native GPU example.
- To run the native programs, follow the website’s first-window walkthrough on Windows and substitute the downloaded `main.cpp`. Link `Composia::Controls` for optional controls lessons. The browser simulations do not compile C++ or use Windows Composition.
- The **Full code** editor starts with the generated program, including the current controls. Free-form edits stay in memory per lesson until reload and take precedence for full downloads. Use **Restore generated code** to switch back to the live parameters.

## Validate all native examples

Run `npm run guide:export` in this directory to generate a separate CMake project under `out/guide-examples` at the repository root. Each exercise produces a default and a solved C++23 program using the browser exporter. The command only generates files.

To compile the programs on Windows, first bootstrap and build the checkout using the repository instructions. In an x64 Visual Studio developer PowerShell session with clang-cl and Ninja on the path, run from `website`

```powershell
$repo = (Resolve-Path ..).Path
cmake -S ../out/guide-examples -B ../out/guide-build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang-cl `
  "-DCMAKE_TOOLCHAIN_FILE=$repo/external/vcpkg/scripts/buildsystems/vcpkg.cmake" `
  "-DVCPKG_INSTALLED_DIR=$repo/out/vcpkg_installed" `
  "-DVCPKG_MANIFEST_DIR=$repo" -DVCPKG_MANIFEST_MODE=ON `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static -DVCPKG_HOST_TRIPLET=x64-windows-static
cmake --build ../out/guide-build --parallel 4
```

The executables are named `guide-<id>.exe` and `guide-<id>-solution.exe`.

Restart the dev server after editing upstream files read directly from the repository. A fresh production build reads them again.
