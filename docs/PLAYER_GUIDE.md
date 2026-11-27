# Player guide hosting

The player guide is a self-contained static page in `docs/player-guide/index.html`.
GitHub Pages serves it at <https://dafioram.github.io/dead-space-mobile-pc/>.
The workflow uploads only `docs/player-guide/` as the website root.

## First deployment

1. In the repository's **Settings > Pages > Build and deployment**, select
   **GitHub Actions** as the Source and save if prompted. The workflow expects
   Pages to be enabled; it does not change repository settings automatically.
2. Merge the guide and `.github/workflows/pages.yml` into `main`.
3. Open **Actions > Player guide (GitHub Pages)** and check the deployment.
   If the merge happened before setting the source, use **Run workflow** on `main`.
4. Open the site URL shown by the successful `github-pages` deployment.

If an existing `github-pages` environment limits deployment branches, allow
`main`. Follow any approval requirements already configured for that environment.

## Editing and previewing

Edit `docs/player-guide/index.html`; its CSS and JavaScript are inline, with no
build step or external assets required. Open it directly in a browser, or serve
it locally from the repository root:

```sh
python3 -m http.server 8000 --directory docs/player-guide
```

Visit <http://localhost:8000/>. Check search, section filters, expand/collapse,
spoiler reveal, section links after searching, and a narrow mobile viewport.
With JavaScript disabled, the content and individual expandable cards still work.

Changes merged into `main` under `docs/player-guide/` automatically redeploy.
You can also run the Pages workflow manually on `main`. No game build or release
is required to publish an updated guide. Existing build/release workflows are
independent of Pages (the current build workflow also runs on documentation pushes).

Keep this directory limited to public guide content. Do not add private game
archives, extracted assets, saves, recordings, screenshots, dumps or logs.
Preserve the guide's source attribution and share-alike licence notice when editing.
