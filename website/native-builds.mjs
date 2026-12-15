// CI downloads are deliberately separate from the release catalog and updater.
const repo = 'zengyiqian2014-boop/mnOS';
const base = 'https://github.com/' + repo;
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
