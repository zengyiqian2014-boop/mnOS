# Build URLs from the trusted repository and only accept the corresponding
# immutable asset name, size and digest returned by GitHub.
def trusted_asset($version; $entry):
  . as $releases |
  (if ($entry|has("filename")) then $entry.filename else $entry.name end) as $name |
  ("https://github.com/" + $repo + "/releases/download/" + $version + "/" + $name) as $url |
  [ $releases[] | select(.tag_name == $version and .draft == false) |
    .assets[] | select(.name == $name and .browser_download_url == $url and
      .digest == ("sha256:" + $entry.sha256) and .size == $entry.bytes)
  ] as $matches |
  if ($matches|length) != 1 then error("Missing or changed asset "+$name)
  else {name:$name, url:$url, bytes:$entry.bytes, sha256:$entry.sha256,
    kind:(if ($name|endswith(".deb")) then "patch" elif ($name|contains("-lite-")) then "lite" else "full" end),
    edition:(if ($name|contains("native")) then "native" else "linux" end),
    delivery:(if ($name|contains("-online-")) then "online" else "offline" end),
    architecture:($entry.architecture // (if ($name|test("(amd64|x86_64)")) then "amd64"
      elif ($name|contains("arm64")) then "arm64" else "all" end)),
    version:$entry.version, release:("https://github.com/"+$repo+"/releases/tag/"+$version)}
  end;
. as $releases |
{schema:1, latest_linux_runtime:$version, updated:$updated,
 resources:([($packages[0][] as $pkg | $releases | trusted_asset("updates-stable";$pkg)),
             ($media[0][] as $iso | $releases | trusted_asset($iso.version;$iso))]
          | sort_by(.kind,.edition,.architecture,.version,.name))}
