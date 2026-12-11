import assert from 'node:assert/strict';
import {execFileSync, spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {once} from 'node:events';
import {mkdtempSync, rmSync} from 'node:fs';
import {createServer} from 'node:net';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {chromium} from 'playwright';

const [legacyPath, currentPath = 'build/supersimplechat'] = process.argv.slice(2);
assert.ok(legacyPath, 'Usage: node tests/pwa_upgrade.mjs LEGACY_BINARY [CURRENT_BINARY]');
const legacy = resolve(legacyPath), current = resolve(currentPath);
const version = app => JSON.parse(execFileSync(app, ['version', '--json'], {encoding:'utf8'}));
const previous = version(legacy);
const previousVersion = previous.supersimplechat.replace(/^v/, '');
assert.ok(previous.svelte || ['0.7.8', '0.9.0'].includes(previousVersion));
const release = version(current);
assert.ok(release.svelte);

const pending = createServer().listen(0, '127.0.0.1');
await once(pending, 'listening');
const address = `127.0.0.1:${pending.address().port}`;
await new Promise(done => pending.close(done));
const base = `http://${address}`;
const temp = mkdtempSync(join(tmpdir(), 'ssc-upgrade-'));
const env = {
    PATH:process.env.PATH, BARE_DB:join(temp, 'chat.db'), BARE_LISTEN:address,
    BARE_HOST:address, BARE_ORIGIN:base, CHAT_UPLOAD_DIR:join(temp, 'uploads'),
    CHAT_BLOB_DIR:join(temp, 'objects'),
};
const timeout = {timeout:15_000};
const useUpdateHint = process.env.SSC_TEST_UPDATE_HINT === '1';
let server, browser;

async function until(test, message) {
    const deadline = Date.now() + timeout.timeout;
    while (Date.now() < deadline) {
        if (await test()) return;
        await delay(100);
    }
    assert.fail(message);
}

async function start(app) {
    server = spawn(app, ['start'], {env, stdio:['ignore', 'ignore', 'pipe']});
    let errors = '';
    server.stderr.on('data', chunk => { errors += chunk; });
    await until(async () => {
        assert.equal(server.exitCode, null, errors);
        return (await fetch(base + '/health/ready').catch(() => null))?.ok;
    }, 'The application did not start');
}

async function stop() {
    if (!server || server.exitCode !== null) return;
    const exited = once(server, 'exit');
    server.kill('SIGTERM');
    await exited;
    server = null;
}

async function publicAsset(path, policy) {
    const headers = {'Accept-Encoding':'identity'};
    const response = await fetch(base + path, {headers});
    assert.equal(response.status, 200, path);
    assert.match(response.headers.get('cache-control') || '', policy, path);
    const etag = response.headers.get('etag');
    assert.ok(etag, path);
    const bytes = Buffer.from(await response.arrayBuffer());
    const conditional = await fetch(base + path, {headers:{...headers, 'If-None-Match':etag}});
    assert.equal(conditional.status, 304, path);
    assert.equal((await conditional.arrayBuffer()).byteLength, 0, path);
    return bytes;
}

const updateButton = page => page.getByRole('button', {name:'Update available', exact:true});
const releaseDialog = page => page.getByRole('dialog', {name:'What’s new', exact:true});
const quickRefresh = page => page.getByRole('button', {name:'Refresh to update now', exact:true});
const refresh = page => releaseDialog(page).getByRole('button', {name:'Refresh to update', exact:true});
const workerRelease = source => JSON.parse(/^const PWA_RELEASE = (.*);$/m.exec(source)?.[1] ?? 'null');

async function checkChangelog(page, notes, pending = false) {
    const profile = page.getByRole('button', {name:'Profile menu', exact:true});
    const changelog = page.getByRole('button', {name:'What’s new', exact:true});
    const dialog = releaseDialog(page);
    await profile.click(timeout);
    await changelog.waitFor(timeout);
    assert.ok(await changelog.evaluate(button => button.nextElementSibling.matches('[data-do="install"]')));
    await changelog.click(timeout);
    await dialog.waitFor(timeout);
    assert.equal(await profile.getAttribute('aria-expanded'), 'false');
    if (notes) await dialog.getByRole('heading', {name:notes.title, exact:true}).waitFor(timeout);
    assert.equal(await refresh(page).count(), pending ? 1 : 0);
    await dialog.getByRole('button', {name:pending ? 'Later' : 'Done', exact:true}).click(timeout);
    await dialog.waitFor({state:'hidden', ...timeout});
    assert.equal(await profile.evaluate(button => button === document.activeElement), true);
}

async function checkUpdateHint(page, notes, mobile = false) {
    if (mobile && (await page.locator('#mobile-sidebar').getAttribute('aria-expanded')) === 'false')
        await page.locator('#mobile-sidebar').click(timeout);
    const trigger = updateButton(page);
    const full = releaseDialog(page);
    await trigger.waitFor(timeout);
    assert.equal(await page.getByRole('button', {name:'Profile menu', exact:true}).count(), 1);
    assert.equal(await page.locator('.rail-bottom > button[data-do="settings"]').isVisible(), !mobile);
    await trigger.click(timeout);
    if (!notes) {
        await quickRefresh(page).waitFor(timeout);
        assert.equal(await full.count(), 0);
        await quickRefresh(page).press('Escape');
        assert.equal(await trigger.getAttribute('aria-expanded'), 'false');
        assert.equal(await trigger.evaluate(button => button === document.activeElement), true);
        return;
    }
    await full.getByRole('heading', {name:notes.title, exact:true}).waitFor(timeout);
    assert.ok((await full.locator('.update-notes-version').innerText()).endsWith(notes.version));
    assert.equal(await quickRefresh(page).count(), 0);
    const reader = full.getByRole('region', {name:'Release notes'});
    if (mobile) {
        assert.deepEqual(await full.evaluate(dialog => [dialog.offsetWidth, dialog.offsetHeight]),
            await page.evaluate(() => [innerWidth, innerHeight]));
        const path = page.url();
        await page.goBack();
        await full.waitFor({state:'hidden', ...timeout});
        assert.equal(page.url(), path);
        assert.equal(await trigger.isVisible(), true);
        await page.goForward();
        await full.waitFor(timeout);
        await full.getByRole('button', {name:'Back', exact:true}).click(timeout);
    } else {
        await page.setViewportSize({width:1200, height:525});
        const {scrollTop, clientHeight, scrollHeight} = await reader.evaluate(region => {
            region.scrollTop = region.scrollHeight;
            return {scrollTop:region.scrollTop, clientHeight:region.clientHeight, scrollHeight:region.scrollHeight};
        });
        assert.ok(Math.abs(scrollTop - (scrollHeight - clientHeight)) <= 1);
        assert.equal(await refresh(page).isVisible(), true);
        await full.getByRole('button', {name:'Later', exact:true}).click(timeout);
    }
    await full.waitFor({state:'hidden', ...timeout});
    assert.equal(await trigger.evaluate(button => button === document.activeElement), true);
}

try {
    await start(legacy);
    browser = await chromium.launch({channel:'chromium', args:['--no-sandbox']});
    const context = await browser.newContext();
    const original = await context.newPage();
    const opened = await original.request.post(base + '/authenticate/register', {
        headers:{Origin:base},
        data:{email:'upgrade@example.test', password:'upgrade-test-password', name:'Upgrade Owner'},
    });
    assert.equal(opened.status(), 200);
    const {workspaces:[workspace]} = await (await original.request.get(base + '/state')).json();
    const key = workspace.url_key;
    const workspacePath = `/app/${key}`;
    const workspaceApi = `/w/${workspace.id}`;
    const {channels:[channel]} = await (await original.request.get(base + workspaceApi + '/state')).json();
    const conversation = `${workspacePath}/channel/${channel.id}`;
    await original.goto(base + conversation);
    const previousScript = previous.svelte ? 'script[src$="/workspace.js"]' : 'script[src^="/assets/chat/app.js"]';
    assert.equal(await original.locator(previousScript).count(), 1);
    const csrf = await original.locator('meta[name="csrf-token"]').getAttribute('content');
    const body = 'Kept across the application upgrade';
    const before = await original.request.post(base + `${workspaceApi}/c/${channel.id}/messages/send`, {
        headers:{Origin:base, 'X-CSRF-Token':csrf}, data:{body},
    });
    assert.equal(before.status(), 200);
    await original.getByText(body, {exact:true}).waitFor(timeout);
    await original.waitForFunction(() => navigator.serviceWorker.controller !== null, undefined, timeout);
    const [legacyCache] = await original.evaluate(() => caches.keys());
    assert.match(legacyCache, previous.svelte ? /^supersimplechat-shell-[a-f0-9]{24}$/ : /^supersimplechat-shell-v\d+$/);
    const previousNotes = workerRelease(await (await fetch(base + '/sw.js')).text());
    const hasRailUpdate = await original.locator('#app-update-notes').count() === 1;
    let mobile;
    if (useUpdateHint && hasRailUpdate) {
        const email = 'upgrade-member@example.test';
        const invitation = await original.request.post(base + workspaceApi + '/settings/invite', {
            headers:{Origin:base, 'X-CSRF-Token':csrf}, data:{email, role:'member'},
        });
        assert.equal(invitation.status(), 200);
        const {url} = await invitation.json();
        const invite = new URL(url, base).searchParams.get('invite');
        mobile = await browser.newPage({viewport:{width:390, height:680}, isMobile:true, hasTouch:true});
        const joined = await mobile.request.post(base + '/authenticate/register', {
            headers:{Origin:base}, data:{email, invite, name:'Upgrade Member', password:'upgrade-test-password'},
        });
        assert.equal(joined.status(), 200);
        await mobile.goto(base + conversation);
        await mobile.getByText(body, {exact:true}).waitFor(timeout);
        await mobile.waitForFunction(() => navigator.serviceWorker.controller !== null, undefined, timeout);
    }

    await stop();
    await start(current);
    const worker = (await publicAsset('/sw.js', /no-cache/)).toString('utf8');
    const notes = workerRelease(worker);
    const cache = /^const SHELL = "(supersimplechat-shell-[a-f0-9]{24})"/m.exec(worker)[1];
    const assets = JSON.parse(/^const ASSET_INTEGRITY = (.*);$/m.exec(worker)[1]);
    await publicAsset('/manifest.webmanifest', /no-cache/);
    await publicAsset('/offline', /no-cache/);

    // The old worker still controls this browser, while a fresh navigation gets the new application.
    const advanced = `${workspacePath}/preferences/advanced`;
    const warm = await context.newPage();
    const shell = await warm.goto(base + advanced);
    assert.equal(shell.status(), 200);
    assert.match(shell.headers()['cache-control'], /private.*no-store/);
    await warm.getByText(`Version ${release.supersimplechat}`, {exact:true}).waitFor(timeout);
    if (previous.svelte) {
        assert.equal(await original.locator('meta[name="application-version"]').getAttribute('content'), previous.supersimplechat);
        assert.notEqual(cache, legacyCache);
    } else assert.equal(await original.locator('meta[name="application-version"]').count(), 0);
    const path = await warm.locator('script[src$="/workspace.js"]').getAttribute('src');
    const [, build] = /^\/assets\/pwa\/([a-f0-9]{24})\/workspace\.js$/.exec(path);
    const script = await publicAsset(path, /public.*max-age=31536000.*immutable/);
    assert.equal('sha256-' + createHash('sha256').update(script).digest('base64'), assets[path]);
    const staleBuild = (build[0] === '0' ? '1' : '0') + build.slice(1);
    assert.equal((await fetch(base + path.replace(build, staleBuild))).status, 404);
    for (const name of ['background-segmenter.mjs', 'tf.mjs', 'tfjs-backend-wasm-simd.wasm', 'model.json', 'group1-shard1of1.bin']) {
        const url = `/assets/pwa/${build}/${name}`;
        const bytes = await publicAsset(url, /immutable/);
        assert.equal('sha256-' + createHash('sha256').update(bytes).digest('base64'), assets[url], name);
    }
    const privateResponse = await warm.request.get(base + workspaceApi + '/state');
    assert.match(privateResponse.headers()['cache-control'], /private.*no-store/);

    await warm.evaluate(async () => (await navigator.serviceWorker.getRegistration())?.update());
    await warm.waitForFunction(async () => (await navigator.serviceWorker.getRegistration())?.waiting?.state === 'installed',
        undefined, timeout);
    assert.equal(await updateButton(warm).count(), 0);
    const installed = context.serviceWorkers().at(-1);
    assert.ok(installed);
    if (useUpdateHint && hasRailUpdate) {
        await mobile.evaluate(async () => (await navigator.serviceWorker.getRegistration())?.update());
        await checkUpdateHint(original, notes);
        await checkUpdateHint(mobile, notes, true);
        if (notes && await original.locator('#profile-toggle ~ .account-menu [aria-controls="app-update-notes"]').count())
            await checkChangelog(original, notes, true);
        for (const page of [original, mobile]) {
            await updateButton(page).click(timeout);
            await (notes ? refresh(page) : quickRefresh(page)).click(timeout);
        }
        await until(async () => (await mobile.locator('meta[name="application-version"]').getAttribute('content')) === release.supersimplechat,
            'The mobile tab did not load the new application version');
        await checkChangelog(mobile, notes ?? previousNotes);
        await mobile.close();
    } else if (useUpdateHint) {
        await original.getByRole('button', {name:'Profile menu · Update available', exact:true}).click(timeout);
        await original.getByRole('button', {name:'Update and reload', exact:true}).click(timeout);
    } else {
        await original.reload();
    }
    await original.getByText(body, {exact:true}).waitFor(timeout);
    await until(async () => (await original.locator('meta[name="application-version"]').getAttribute('content')) === release.supersimplechat,
        'The existing tab did not load the new application version');
    assert.equal(await original.getByRole('button', {name:'Profile menu · Update available', exact:true}).count(), 0);
    assert.equal(await updateButton(original).count(), 0);
    await checkChangelog(original, notes ?? previousNotes);
    await Promise.all([original.close(), warm.close()]);
    await until(() => installed.evaluate(async oldCache => !(await caches.has(oldCache)), legacyCache).catch(() => false),
        'The previous cache was not removed after the old tabs closed');
    const upgraded = await context.newPage();
    await upgraded.goto(base + advanced);
    await upgraded.getByText(`Version ${release.supersimplechat}`, {exact:true}).waitFor(timeout);
    await upgraded.waitForFunction(() => navigator.serviceWorker.controller !== null, undefined, timeout);
    const stored = await upgraded.evaluate(async key => {
        const names = await caches.keys();
        const entries = await (await caches.open(key)).keys();
        return {names, paths:entries.map(entry => new URL(entry.url).pathname)};
    }, cache);
    assert.deepEqual(stored.names, [cache]);
    assert.ok(stored.paths.includes('/offline'));
    assert.ok(stored.paths.every(url => Object.hasOwn(assets, url)));

    await context.setOffline(true);
    await upgraded.reload();
    await upgraded.getByRole('heading', {name:'You’re offline.'}).waitFor(timeout);
    await context.setOffline(false);
    await upgraded.goto(base + conversation);
    await upgraded.getByText(body, {exact:true}).waitFor(timeout);
    console.log(`v${previousVersion} upgrade, existing tab, asset integrity and cache policies, offline and Advanced version passed`);
} finally {
    await browser?.close();
    await stop();
    rmSync(temp, {recursive:true, force:true});
}
