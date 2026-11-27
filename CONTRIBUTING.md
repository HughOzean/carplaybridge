# Contributing to the PlayBridge website

This repository contains the English and Simplified Chinese website and its APK release metadata. Website fixes, translations and accessibility improvements are welcome.

## Run the site locally

From a checkout of your fork, use Node.js 22 and npm.

```sh
npm ci
npm run dev -- --hostname 127.0.0.1 --port 3101
```

Open the [English homepage](http://127.0.0.1:3101/) or the [Chinese homepage](http://127.0.0.1:3101/zh/). Shared page content and navigation live in `src/components/`. When changing user-facing text, update both translations and any corresponding accessible labels.

## Check a change

Stop the development server before building. Run the same type check and static export used for pull requests, then preview the export under the GitHub Pages path.

```sh
npm run typecheck
NEXT_PUBLIC_BASE_PATH=/carplaybridge npm run build
npm start -- --base-path /carplaybridge --port 3101
```

Visit [the local Pages preview](http://127.0.0.1:3101/carplaybridge/). For navigation or layout changes, check both languages on desktop and mobile. Try the changed controls with the keyboard and confirm that switching languages preserves the current section.

## Report a problem or submit a pull request

For a website issue, include the page URL, language, browser, reproduction steps and the expected and observed behavior. For a pull request, describe the change and how you checked it. Screenshots help reviewers compare visible changes.

For APK metadata updates, record the binary verification in `docs/releases/` and update `src/data/release.json` with the matching versioned download and checksum. For device compatibility claims, include the phone, OS, receiver and observed result.
