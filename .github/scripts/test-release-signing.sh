#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Exercise the exact workflow shell bodies, including real gpg/gpgv and APT
# metadata. GitHub transport and OIDC are simulated. This never publishes.
set -euo pipefail
set +x
umask 077
export LC_ALL=C
unset GH_TOKEN GITHUB_TOKEN PRIVATE_SIGNING_MATERIAL EXPECTED_PRIMARY
cd "$(dirname "$0")/../.."
root=$PWD
GIT_DIR=$(git rev-parse --absolute-git-dir)
GITHUB_SHA=$(git rev-parse HEAD)
export GIT_DIR GITHUB_SHA
tmp=$(mktemp -d)
GNUPGHOME=$(mktemp -d /dev/shm/mnos-test.XXXXXXXX)
export GNUPGHOME
trap 'gpgconf --kill gpg-agent || true; rm -rf -- "$tmp" "$GNUPGHOME"' EXIT
export GITHUB_REPOSITORY=zengyiqian2014-boop/mnOS GITHUB_EVENT_NAME=push GITHUB_REF=refs/heads/main
export GH_REPO=$GITHUB_REPOSITORY FIXTURES=$tmp RUNNER_TEMP="$tmp/runner"
export PATH="$tmp/bin:$PATH"
mkdir -p "$tmp"/{bin,repo/live/keys,repo/.github,runner,old,new,medium}
cp -r live/update "$tmp/repo/live/"
workflow=.github/workflows/sign-metadata.yml
step() {
    awk -v name="$1" '
      $0 == "      - name: "name {inside=1}
      inside && /^        run: \|$/ {body=1;next}
      body && /^          / {print substr($0,11);next}
      body {exit}
    ' "$workflow" > "$2"
    test -s "$2"
}
step 'Verify attested bytes from the exact producer' "$tmp/check.sh"
step 'Sign the verified metadata in an ephemeral keyring' "$tmp/sign.sh"
! grep -q 'actions/checkout' "$workflow" || exit 1
[[ $(grep -c 'secrets[.]MNOS_ARCHIVE_KEY_V2' .github/workflows/*.yml | awk -F: '{n+=$2}END{print n}') == 1 ]]
[[ $(grep -c 'secrets[.]MNOS_ARCHIVE_KEY_V2' "$workflow") == 1 ]]
if grep -Eq 'MNOS_APT_SIGNING_KEY|secrets: *inherit' .github/workflows/*.yml; then
    echo 'A workflow still has access to a legacy or inherited key.' >&2
    exit 1
fi

cat > "$tmp/bin/gh" <<'MOCK'
#!/bin/bash
set -euo pipefail
case "$1 $2" in
    'attestation verify')
        [[ -s $3 && ${ATTEST:-true} == true ]]
        case $3 in
            unsigned/catalog.json) producer=catalog ;;
            unsigned/Release|incoming/*/*.deb) producer=resources ;;
            */mnos-media.json) producer=publish-native-guest ;;
            *) exit 1 ;;
        esac
        [[ " $* " == *" --repo $GH_REPO "* && " $* " == *" --source-ref refs/heads/main "* &&
           " $* " == *" --signer-workflow $GH_REPO/.github/workflows/$producer.yml "* &&
           " $* " == *" --source-digest $GITHUB_SHA "* && " $* " == *" --signer-digest $GITHUB_SHA "* &&
           " $* " == *" --deny-self-hosted-runners "* ]]
        ;;
    'release download')
        tag=$3; shift 3
        opts=()
        while (($#)); do
            case $1 in
                --pattern) opts+=("$2") ;;
                --dir) dir=$2 ;;
                *) exit 1 ;;
            esac
            shift 2
        done
        case "$tag" in
            updates-stable) from=$FIXTURES/${SOURCE:-old} ;;
            v9.0-native-preview.1) from=$FIXTURES/medium ;;
            *) exit 1 ;;
        esac
        for pattern in "${opts[@]}"; do
            case $pattern in
                '*.deb') cp "$from"/*.deb "$dir/" ;;
                *) cp "$from/$pattern" "$dir/" ;;
            esac
        done ;;
    "api repos/$GH_REPO/branches/main") printf '%s\n' "${TIP:-$GITHUB_SHA}" ;;
    "api repos/$GH_REPO/contents/live/keys/mnos-archive.gpg?ref=$GITHUB_SHA") base64 live/keys/mnos-archive.gpg ;;
    "api repos/$GH_REPO/compare/"*) printf '%s\n' "${RELATION:-identical}" ;;
    'api --paginate') jq -cs '.' "$FIXTURES/releases.json" ;;
    *) echo 'Unexpected GitHub operation in isolated test.' >&2; exit 1 ;;
esac
MOCK
chmod +x "$tmp/bin/gh"

cd "$tmp/repo"
keyring=$PWD/live/keys/mnos-archive.gpg
gpg --batch --pinentry-mode loopback --passphrase '' --quick-generate-key \
    'Isolated signing fixture <qa@example.invalid>' ed25519 sign 1d
primary=$(gpg --batch --with-colons --list-secret-keys | awk -F: '$1=="fpr"{print $10}')
gpg --batch --export "$primary" > "$keyring"
[[ $primary =~ ^[0-9A-F]{40}$ ]]
export EXPECTED_PRIMARY=$primary
count=0
reject() {
    if "$@" > "$tmp/reject.log" 2>&1; then
        echo "Expected refusal at check $((count+1))" >&2
        exit 1
    fi
    count=$((count+1))
}
sign() (
    PRIVATE_SIGNING_MATERIAL=$(gpg --batch --armor --export-secret-keys "$primary")
    export PRIVATE_SIGNING_MATERIAL EXPECTED_PRIMARY=${1:-$primary}
    exec bash "$tmp/sign.sh"
)
bind() { export GITHUB_WORKFLOW_REF="$GH_REPO/.github/workflows/$1.yml@refs/heads/main"; }
build() {
    local version=$1 dest=$2 trust=${3:-$keyring} arch pkg
    mkdir -p "$tmp/pkg/DEBIAN"
    chmod 755 "$tmp/pkg/DEBIAN"
    for arch in amd64 arm64; do
        for pkg in mnos-runtime mnos-auth mnos-full; do
            if [[ $pkg == mnos-runtime ]]; then
                install -Dm644 "$trust" "$tmp/pkg/usr/share/keyrings/mnos-archive.gpg"
            else
                rm -f "$tmp/pkg/usr/share/keyrings/mnos-archive.gpg"
            fi
            printf 'Package: %s\nVersion: %s\nArchitecture: %s\nMaintainer: QA <qa@example.invalid>\nDescription: Test package\n' \
                "$pkg" "$version" "$arch" > "$tmp/pkg/DEBIAN/control"
            dpkg-deb -Znone --root-owner-group --build "$tmp/pkg" "$dest/${pkg}_${version}_$arch.deb" >/dev/null
        done
    done
}
build 2.4.0 "$tmp/old"
bash live/update/repository.sh "$tmp/old" "$primary"
build '2.5~preview1' "$tmp/new"
for arch in amd64 arm64; do
    mkdir -p incoming/packages-"$arch"
    cp "$tmp/new"/*_"$arch".deb "incoming/packages-$arch/"
done
printf '%s\n' '2.5~preview1' > live/VERSION
echo '{"version":"2.5~preview1"}' > .github/runtime-release-request.json
bind resources
# Only the independently approved index is used as the old version floor.
# The old public key is a regular file in retired runtime packages.
gpg --batch --pinentry-mode loopback --passphrase '' --quick-generate-key \
    'Former signing fixture <former@example.invalid>' ed25519 sign 1d
former=$(gpg --batch --with-colons --list-keys former@example.invalid | awk -F: '$1=="fpr"{print $10}')
[[ $former =~ ^[0-9A-F]{40}$ && $former != "$primary" ]]
gpg --batch --export "$former" > "$tmp/former.gpg"
mkdir "$tmp"/{retired,mixed,foreign}
build 2.4.0 "$tmp/retired" "$tmp/former.gpg"
bash live/update/repository.sh "$tmp/retired" "$former"
reject env SOURCE=retired bash live/update/prepare-repository.sh
rm -rf resources
request=.github/runtime-release-request.json
cp "$request" "$tmp/normal"
rotation() {
    jq --arg hash "$(sha256sum "$1/Packages" | cut -d' ' -f1)" \
        '.previous_packages_sha256=$hash' "$tmp/normal" > "$request"
}
rotation "$tmp/retired"
SOURCE=retired bash live/update/prepare-repository.sh
[[ $(find resources -name '*.deb' | wc -l) == 6 ]]
if grep -Fq 'Version: 2.4.0' resources/Packages; then exit 1; fi
mv resources "$tmp/migrated"
bash live/update/repository.sh "$tmp/migrated" "$primary"
rotation "$tmp/migrated"
reject env SOURCE=migrated bash live/update/prepare-repository.sh
rm -rf resources
cp "$tmp/normal" "$request"
# Even when historical assets remain downloadable, the next ordinary run
# must select only the files named by the new index.
cp "$tmp/retired"/*.deb "$tmp/migrated/"
SOURCE=migrated bash live/update/prepare-repository.sh
[[ $(find resources -name '*.deb' | wc -l) == 6 ]]
rm -rf resources
cp "$tmp/migrated"/*.deb "$tmp/mixed/"
bash live/update/repository.sh "$tmp/mixed" "$primary"
printf '%s\n' "$GITHUB_SHA" > "$tmp/mixed/SOURCE_COMMIT.txt"
reject env SOURCE=mixed bash live/update/prepare-repository.sh
grep -q 'different archive key' "$tmp/reject.log"
rm -rf resources
reject bash live/update/verify-repository.sh "$tmp/mixed"
grep -q 'different archive key' "$tmp/reject.log"
build '2.5~preview1' "$tmp/foreign" "$tmp/former.gpg"
cp "$tmp/foreign"/mnos-runtime_*_arm64.deb incoming/packages-arm64/
reject bash live/update/prepare-repository.sh
grep -q 'different archive key' "$tmp/reject.log"
rm -rf resources
cp "$tmp/new"/mnos-runtime_*_arm64.deb incoming/packages-arm64/
echo 'ARCHIVE ROTATION PASS dual-architecture transition, no retired rollback, same-key versions preserved'
reject env ATTEST=false bash live/update/prepare-repository.sh
rm -rf resources
printf x >> "$tmp/old/mnos-runtime_2.4.0_amd64.deb"
reject bash live/update/prepare-repository.sh
rm -rf resources
truncate -s -1 "$tmp/old/mnos-runtime_2.4.0_amd64.deb"
bash live/update/prepare-repository.sh
[[ $(find resources -name '*.deb' | wc -l) == 12 ]]
export KIND=apt
mkdir unsigned
cp resources/Release unsigned/
reject env GITHUB_EVENT_NAME=workflow_dispatch bash "$tmp/check.sh"
reject env ATTEST=false bash "$tmp/check.sh"
reject env TIP=old bash "$tmp/check.sh"
reject env EXPECTED_PRIMARY=0000000000000000000000000000000000000000 bash "$tmp/check.sh"
reject env GITHUB_WORKFLOW_REF=untrusted bash "$tmp/check.sh"
touch unsigned/extra
reject bash "$tmp/check.sh"
rm unsigned/extra
bash "$tmp/check.sh"
reject sign 117234CA3D793137BE651EC6D2F2944324FA4E65
reject sign 0000000000000000000000000000000000000000
printf 'changed\n' >> unsigned/Release
reject sign
cp resources/Release unsigned/
sign "$primary"
cp signed/* resources/
bash live/update/verify-repository.sh resources
for name in Packages Packages.gz Release InRelease Release.gpg SHA256SUMS SOURCE_COMMIT.txt \
            mnos-auth_2.4.0_arm64.deb mnos-runtime_2.5.preview1_amd64.deb; do
    cp "resources/$name" "$tmp/copy"
    printf X | dd of="resources/$name" conv=notrunc status=none bs=1 seek=2
    reject bash live/update/verify-repository.sh resources
    mv "$tmp/copy" "resources/$name"
done
touch resources/extra.deb
reject bash live/update/verify-repository.sh resources
rm resources/extra.deb
bash live/update/verify-repository.sh resources
bash live/update/archive-index.sh resources "$keyring" > "$tmp/index.json"
baseline=$(sha256sum resources/Packages | cut -d' ' -f1)
bash live/update/archive-index.sh resources "$keyring" "$baseline" | cmp - "$tmp/index.json"
reject bash live/update/archive-index.sh resources "$keyring" "${GITHUB_SHA}000000000000000000000000"

# A new authenticated receipt may add a download, unrelated uploads may not.
rm -rf signed unsigned
mkdir unsigned
bind catalog
export KIND=catalog
echo '{"schema":1,"resources":[]}' > resources/catalog.json
gpg --batch --local-user "$primary" --clearsign -o resources/catalog.json.asc resources/catalog.json
printf 'QA media\n' > "$tmp/medium/mnOS-native-9.0-preview.1-amd64.iso"
bash live/update/record-media.sh v9.0-native-preview.1 "$tmp/medium"
jq -n --arg repo "$GH_REPO" --slurpfile pkgs "$tmp/index.json" --slurpfile media "$tmp/medium/mnos-media.json" '
    def asset($v): (.filename // .name) as $name |
        {name:$name, size:.bytes, digest:("sha256:"+.sha256),
         browser_download_url:("https://github.com/"+$repo+"/releases/download/"+$v+"/"+$name)};
    [{tag_name:"updates-stable",draft:false,assets:[$pkgs[0][]|asset("updates-stable")]},
     {tag_name:$media[0].release,draft:false,assets:([{name:"mnos-media.json"},{name:"unreviewed.iso"}]+
        [$media[0].media[]|asset($media[0].release)])}]' > "$tmp/releases.json"
export SOURCE=repo/resources
reject env ATTEST=false bash live/update/catalog.sh prepare bad1
reject env RELATION=diverged bash live/update/catalog.sh prepare bad2
bash live/update/catalog.sh prepare prepared
jq -e '.latest_linux_runtime=="2.5~preview1" and (.resources|length)==13 and
   ([.resources[]|select(.edition=="native" and .kind=="full")]|length)==1 and
   all(.resources[]; .name!="unreviewed.iso")' prepared/catalog.json >/dev/null
cp prepared/catalog.json unsigned/
GITHUB_EVENT_NAME=workflow_run bash "$tmp/check.sh"
sign "$primary"
gpgv --keyring "$keyring" --output - < signed/catalog.json.asc | cmp - prepared/catalog.json
cp signed/catalog.json.asc prepared/
printf '\n' >> prepared/catalog.json
reject bash live/update/catalog.sh publish prepared
for field in '.size=0' '.digest="sha256:bad"' '.browser_download_url="https://example.invalid/"'; do
    jq ".[1].assets[-1] |= ($field)" "$tmp/releases.json" > "$tmp/mutated"
    mv "$tmp/releases.json" "$tmp/clean"
    mv "$tmp/mutated" "$tmp/releases.json"
    reject bash live/update/catalog.sh prepare bad3
    rm -rf bad3
    mv "$tmp/clean" "$tmp/releases.json"
done
[[ $(git rev-parse HEAD) == "$GITHUB_SHA" && -d "$root/live/update" ]]
echo "RELEASE SIGNING PASS two architectures, two versions, signed APT and catalog, $count refusals"
