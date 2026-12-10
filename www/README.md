# supersimple.chat website

This directory builds the public website and operator documentation into static files. Operator guides live in `../docs/guides/` and legal pages live in `content/legal/`. `site.mjs` defines the marketing pages and shared layout. CSS, browser code, and media live in `static/`. The build also copies the repository’s installer to `/install.sh`.

Use Node.js 22.12 or later. From the repository root:

```sh
make www-check
npm --prefix www run dev
```

`make www-release` builds, checks, and deploys the site with Wrangler. The Workers configuration serves the files directly at the Cloudflare custom domain `supersimple.chat`. Sign in with `wrangler login` for a manual deploy.

The **Website** GitHub Actions workflow checks pull requests and publishes after site changes on `main` and successful app release builds. Set the repository variable `CLOUDFLARE_ACCOUNT_ID` and repository secret `CLOUDFLARE_API_TOKEN`. For token-based deployment, grant Workers Scripts Write on the account, and Zone Read and Workers Routes Write for the site’s zone. Store the credential in GitHub or your local secret manager. [Cloudflare API token guide](https://developers.cloudflare.com/fundamentals/api/get-started/create-token/)

Production builds resolve the latest stable GitHub release with both Linux binaries and their checksums. The pinned install commands, documentation, and app metadata use that tag. Local builds use the fallback in `site.mjs`, and `SSC_SITE_VERSION` selects a different tag for a manual build.

Run both benchmarks against the same Linux release executable when refreshing the measurements. The website reads the tested version and chart values from `docs/benchmark.json` and `docs/write-benchmark.json`. The same build publishes downloadable results and both plain-text crawler files. The logo is copied from `pwa/public/brand-mark.png`.

To refresh the social cards after updating screenshots or benchmark data, install the root package dependencies and Chromium, then run from the repository root.

```sh
npm ci
npx playwright install chromium
node www/social-cards.mjs
```
