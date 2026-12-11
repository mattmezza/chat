# Super Simple Chat

- `backend/` uses Bare from `../bare`. Build the Svelte PWA in `pwa/` into the same binary with `make`.
- Run `make test` and `npm run test:browser` for app changes. Run `make www-check` for `www/` or `docs/` changes.
- Sign commits and release tags with the maintainer’s GPG key. Omit assistant attribution.

## In-app release notes

- Before tagging a release that warrants an announcement, write the in-app notes in `pwa/src/release-notes.json` under the exact release tag. Verify that the notes match what ships in that release.
- Use plain customer language. Describe what customers can do or what works better for them. Keep security-related information, secrets, and details that could be perceived negatively from a product perspective out of the customer-facing notes.
- If there is any doubt about whether the release needs notes, what to include, or how to word an item, ask the maintainer for approval before shipping.
