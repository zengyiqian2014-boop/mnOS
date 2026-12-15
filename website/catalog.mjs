export const REPOSITORY = 'https://github.com/zengyiqian2014-boop/mnOS';

// A catalog can select a release asset, never arbitrary markup or an external
// executable URL. The system updater separately verifies the OpenPGP signature.
export function readCatalog(value) {
  if (!value || value.schema !== 1 || !Array.isArray(value.resources) || value.resources.length > 5000) throw new Error('Invalid catalog');
  const resources = value.resources.filter(resource => {
    if (!resource || typeof resource !== 'object') return false;
    const { name, url, release, version, bytes, sha256, edition, kind, architecture, delivery } = resource;
    return typeof name === 'string' && name.length < 300 &&
      typeof version === 'string' && /^[a-zA-Z0-9.+~_-]{1,100}$/.test(version) &&
      Number.isSafeInteger(bytes) && bytes > 0 && /^[0-9a-f]{64}$/.test(sha256) &&
      ['native', 'linux'].includes(edition) && ['full', 'lite', 'patch'].includes(kind) &&
      ['amd64', 'arm64', 'all'].includes(architecture) &&
      (delivery === undefined || ['offline', 'online'].includes(delivery)) &&
      (delivery === undefined || delivery === (name.includes('-online-') ? 'online' : 'offline')) &&
      typeof url === 'string' && url.startsWith(`${REPOSITORY}/releases/download/`) &&
      /^https:\/\/github\.com\/zengyiqian2014-boop\/mnOS\/releases\/download\/[a-zA-Z0-9.+~_-]+\/[a-zA-Z0-9.+~_-]+\.(iso|deb)$/.test(url) &&
      typeof release === 'string' && /^https:\/\/github\.com\/zengyiqian2014-boop\/mnOS\/releases\/tag\/[a-zA-Z0-9.+~_-]+$/.test(release);
  }).map(resource => ({ ...resource, delivery: resource.delivery ?? (resource.name.includes('-online-') ? 'online' : 'offline') }));
  if (!resources.length) throw new Error('Empty catalog');
  const updated = new Date(value.updated);
  return { resources, updated: Number.isNaN(updated.valueOf()) ? null : updated };
}

export function findImage(catalog, edition, architecture, kind, delivery = 'offline') {
  const versions = new Intl.Collator('en', { numeric: true, sensitivity: 'base' });
  return catalog?.resources.filter(resource => resource.edition === edition &&
    resource.architecture === architecture && resource.kind === kind && resource.delivery === delivery && resource.name.endsWith('.iso'))
    .sort((a, b) => versions.compare(b.version, a.version))[0] ?? null;
}

export function formatBytes(bytes) {
  return bytes >= 1024 ** 3 ? `${(bytes / 1024 ** 3).toFixed(2)} GiB` : `${(bytes / 1024 ** 2).toFixed(1)} MiB`;
}

// CI downloads are deliberately separate from the release catalog and updater.
const repo = 'zengyiqian2014-boop/mnOS';
const base = REPOSITORY;
const api = 'https://api.github.com/repos/' + repo;
const repoId = 1418872707;
const id = value => Number.isSafeInteger(value) && value > 0;
const knownRepo = value => value?.id === repoId && value.full_name === repo;
const workflows = { full: 'native-desktop.yml', lite: 'native-desktop.yml', apps: 'native-linux-guest.yml' };

export async function nativeBuild(sha, kind, arch, get, now = Date.now()) {
  if (!/^[0-9a-f]{40}$/.test(sha) || !Object.hasOwn(workflows, kind) || !['amd64', 'arm64'].includes(arch)) {
    throw new Error('Invalid build selection');
  }
  const workflow = workflows[kind];
  const index = await get(api + '/actions/workflows/' + workflow + '/runs?branch=main&event=push&head_sha=' + sha + '&per_page=10');
  const run = index?.workflow_runs?.find(r => id(r?.id) && knownRepo(r.repository) &&
    knownRepo(r.head_repository) && r.path === '.github/workflows/' + workflow &&
    r.head_branch === 'main' && r.event === 'push' && r.head_sha === sha);
  if (!run) return { state: 'missing' };
  const page = base + '/actions/runs/' + run.id;
  if (run.status !== 'completed') return { state: 'running', page };
  if (run.conclusion !== 'success') return { state: 'failed', page };
  const files = await get(api + '/actions/runs/' + run.id + '/artifacts?per_page=100');
  const name = 'native-' + kind + '-' + arch;
  const matches = files?.artifacts?.filter(a => a?.name === name);
  if (matches?.length !== 1) return { state: 'missing', page };
  const file = matches[0];
  const source = file.workflow_run;
  if (!id(file.id) || source?.id !== run.id || source.repository_id !== repoId ||
      source.head_repository_id !== repoId || source.head_sha !== sha || source.head_branch !== 'main' ||
      file.expired !== false || !(Date.parse(file.expires_at) > now) ||
      !id(file.size_in_bytes) || !/^sha256:[a-f0-9]{64}$/.test(file.digest)) {
    return { state: 'missing', page };
  }
  return {
    state: 'ready', page, name: name + '.zip', url: page + '/artifacts/' + file.id,
    sha256: file.digest.slice(7), bytes: file.size_in_bytes, expires: Date.parse(file.expires_at)
  };
}
