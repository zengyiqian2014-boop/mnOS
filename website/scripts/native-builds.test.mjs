import { test } from 'node:test';
import assert from 'node:assert/strict';
import { nativeBuild } from '../native-builds.mjs';

const sha = 'a'.repeat(40);
const repo = { full_name: 'zengyiqian2014-boop/mnOS', id: 1418872707 };
const run = {
  id: 412, head_sha: sha, repository: repo, head_repository: repo, head_branch: 'main',
  event: 'push', path: '.github/workflows/native-desktop.yml', status: 'completed', conclusion: 'success'
};
const file = {
  id: 516, name: 'native-lite-arm64', size_in_bytes: 15400000, expired: false,
  expires_at: '2030-01-01T00:00:00Z', digest: 'sha256:' + 'b'.repeat(64),
  workflow_run: { id: run.id, head_sha: sha, repository_id: repo.id, head_repository_id: repo.id, head_branch: 'main' }
};
const now = Date.parse('2026-12-15T00:00:00Z');
function select(change = {}, files = [file], kind = 'lite', arch = 'arm64') {
  return nativeBuild(sha, kind, arch, async url => {
    assert.equal(new URL(url).origin, 'https://api.github.com');
    if (url.includes('/artifacts?')) return { artifacts: files };
    assert.equal(new URL(url).searchParams.get('head_sha'), sha);
    return { workflow_runs: [{ ...run, ...change }] };
  }, now);
}

test('single matching QA ZIP per architecture, no catalog fallback or API-supplied redirect', async () => {
  for (const kind of ['full', 'lite', 'apps']) for (const arch of ['amd64', 'arm64']) {
    const path = '.github/workflows/' + (kind === 'apps' ? 'native-linux-guest.yml' : 'native-desktop.yml');
    const name = 'native-' + kind + '-' + arch;
    const item = await select({ path }, [{ ...file, name, archive_download_url: 'https://example.org' }], kind, arch);
    assert.equal(item.state, 'ready');
    assert.equal(item.name, name + '.zip');
    assert.equal(item.url, 'https://github.com/zengyiqian2014-boop/mnOS/actions/runs/412/artifacts/516');
    assert.equal(item.sha256, 'b'.repeat(64));
  }
});
test('only a successful main push at the selected source may supply a QA download', async () => {
  for (const change of [{ head_sha: 'b'.repeat(40) }, { event: 'pull_request' }, { head_branch: 'other' },
    { head_repository: { ...repo, id: 1 } }, { repository: {} }, { id: '123' }, { path: 'other.yml' },
    { conclusion: 'failure' }, { status: 'in_progress' }]) {
    assert.equal((await select(change)).url, undefined);
  }
  await assert.rejects(nativeBuild(sha, 'linux', 'amd64', () => {}));
  await assert.rejects(nativeBuild('main', 'full', 'amd64', () => {}));
  await assert.rejects(nativeBuild(sha, 'full', 'any', () => {}));
});
test('expired, incomplete, ambiguous or unrelated archives have no link', async () => {
  for (const change of [{ expired: true }, { expires_at: '2020-01-01' }, { digest: null }, { id: -1 },
    { size_in_bytes: 0 }, { name: 'native-full-arm64' }, { workflow_run: null },
    { workflow_run: { ...file.workflow_run, head_sha: 'b'.repeat(40) } },
    { workflow_run: { ...file.workflow_run, id: 60 } }]) {
    assert.equal((await select({}, [{ ...file, ...change }])).url, undefined);
  }
  assert.equal((await select({}, [file, file])).url, undefined);
});
