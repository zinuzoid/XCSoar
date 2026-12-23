#!/usr/bin/env python3
"""Put third-party tarballs that a cloud session cannot download into the
scratch tree.  Run by build_apk.sh; only ever modifies the scratch tree.

Official files are always preferred, and checked against the hash in the
project's libs.py.  Only if they are unreachable does it fall back to a
substitute with a pinned hash, and it prints a SUBSTITUTE line, because a
substitute is worth mentioning when reporting results.
"""
import hashlib, io, json, os, re, subprocess, sys, tarfile

tree, ndk = sys.argv[1], sys.argv[2]
libs_py = os.path.join(tree, 'build/python/build/libs.py')
download = os.path.join(tree, 'output/download')
prefix = os.path.join(tree, 'output/ANDROID/x86_64/lib/x86_64-linux-android')
os.makedirs(download, exist_ok=True)
libs = open(libs_py).read()

# the official GitHub releases of projects whose own site may be blocked
MIRRORS = {
    'openssl': 'https://github.com/openssl/openssl/releases/download/openssl-{v}/openssl-{v}.tar.gz',
    'proj': 'https://github.com/OSGeo/PROJ/releases/download/{v}/proj-{v}.tar.gz',
    'libgeotiff': 'https://github.com/OSGeo/libgeotiff/releases/download/{v}/libgeotiff-{v}.tar.gz',
}
SUBSTITUTES = {
    'tiff': ('https://gitlab.com/libtiff/libtiff/-/archive/v4.6.0/libtiff-v4.6.0.tar.gz',
             'fdd1a2a35b20734a5232527a81d7365eb66e54732bfc44474a3124bcb85221c7', '4.6.0'),
    'lua': ('http://archive.ubuntu.com/ubuntu/pool/universe/l/lua5.4/lua5.4_5.4.4.orig.tar.gz',
            '164c7849653b80ae67bec4b7473b884bf5cc8d2dca05653475ec2ed27b9ebf61', '5.4.4'),
    'sqlite-autoconf': ('https://static.crates.io/crates/libsqlite3-sys/libsqlite3-sys-0.26.0.crate',
                        'afc22eff61b133b115c6e8c74e818c628d6d5e7a502afea6f64dee076dd94326', '3.41.2'),
}

def fetch(url):
    r = subprocess.run(['curl', '-fsSL', '--connect-timeout', '10', '-m', '90', url],
                       capture_output=True)
    return r.stdout if r.returncode == 0 else None

def sha256(data):
    return hashlib.sha256(data).hexdigest()

def repack(data, new_root, path):
    """Rename the top-level directory, which the build derives from the name."""
    mode = 'w:xz' if path.endswith('.xz') else 'w:gz'
    with tarfile.open(fileobj=io.BytesIO(data)) as src, tarfile.open(path, mode) as dst:
        for m in src.getmembers():
            f = src.extractfile(m) if m.isfile() else None
            m.name = '/'.join([new_root] + m.name.split('/')[1:])
            dst.addfile(m, f)

def install_sqlite(data, version):
    clang = os.path.join(ndk, 'toolchains/llvm/prebuilt/linux-x86_64/bin')
    for d in ('lib/pkgconfig', 'include'):
        os.makedirs(os.path.join(prefix, d), exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(data)) as t:
        for m in t.getmembers():
            base = os.path.basename(m.name)
            if m.name.split('/')[1:2] == ['sqlite3'] and base in ('sqlite3.c', 'sqlite3.h', 'sqlite3ext.h'):
                where = download if base.endswith('.c') else os.path.join(prefix, 'include')
                with open(os.path.join(where, base), 'wb') as f:
                    f.write(t.extractfile(m).read())
    obj = os.path.join(download, 'sqlite3.o')
    subprocess.run([clang + '/clang', '--target=x86_64-linux-android27', '-O2', '-fPIC',
                    '-c', os.path.join(download, 'sqlite3.c'), '-o', obj], check=True)
    subprocess.run([clang + '/llvm-ar', 'rcs', os.path.join(prefix, 'lib/libsqlite3.a'), obj], check=True)
    # proj's pkg-config file requires this one
    with open(os.path.join(prefix, 'lib/pkgconfig/sqlite3.pc'), 'w') as f:
        f.write(f'Name: SQLite\nDescription: SQL database engine\nVersion: {version}\n'
                f'Libs: -L{os.path.abspath(prefix)}/lib -lsqlite3\n'
                f'Cflags: -I{os.path.abspath(prefix)}/include\n')

def patch_build(name, want, path):
    """Make the scratch tree accept a substitute."""
    global libs
    if name == 'sqlite-autoconf':   # already installed by install_sqlite()
        p = os.path.join(tree, 'build/thirdparty.py')
        s = open(p).read()
        head, tail = s.split('elif toolchain.is_android:', 1)
        with open(p, 'w') as f:
            f.write(head + 'elif toolchain.is_android:' + tail.replace('        sqlite3,\n', '', 1))
    else:
        libs = libs.replace(want, sha256(open(path, 'rb').read()))
        with open(libs_py, 'w') as f:
            f.write(libs)

# build_apk.sh resets the build files on every run, but there is no need to
# ask blocked hosts again: remember which substitutes are in place
state_path = os.path.join(download, 'substitutes.json')
state = json.load(open(state_path)) if os.path.exists(state_path) else {}

for name in list(MIRRORS) + list(SUBSTITUTES):
    m = re.search(r'\(\s*((?:"[a-z]+://[^"]*/' + re.escape(name) +
                  r'-[\d.]+\.tar\.[a-z0-9]+",?\s*)+)\),\s*"([0-9a-f]{64})"', libs)
    if not m:
        sys.exit(f'{name}: not found in libs.py; the list in prepare_sources.py needs updating')
    urls, want = re.findall(r'"([^"]+)"', m[1]), m[2]
    base = os.path.basename(urls[0])
    path = os.path.join(download, base)
    version = re.search(r'-([\d.]+)\.tar', base)[1]
    if os.path.exists(path) and sha256(open(path, 'rb').read()) == want:
        print('ok          ', base)
        continue
    if state.get(base) == want:
        patch_build(name, want, path)
        print(f'SUBSTITUTE   {base} -> version {SUBSTITUTES[name][2]} (from an earlier run)')
        continue
    if name in MIRRORS:
        urls.insert(0, MIRRORS[name].format(v=version))
    # "http:" hosts do not go through the session's proxy, so try https too
    urls = [u for x in urls for u in (x.replace('http://', 'https://'), x)]
    data = next((d for d in map(fetch, dict.fromkeys(urls)) if d and sha256(d) == want), None)
    if data:
        with open(path, 'wb') as f:
            f.write(data)
        print('ok          ', base)
        continue
    if name not in SUBSTITUTES:
        sys.exit(f'{base}: cannot be downloaded')
    url, pinned, have = SUBSTITUTES[name]
    data = fetch(url)
    if not data or sha256(data) != pinned:
        sys.exit(f'{base}: neither the official file nor the substitute is available')
    if name == 'sqlite-autoconf':
        install_sqlite(data, have)
    else:
        repack(data, base.split('.tar')[0], path)
    patch_build(name, want, path)
    state[base] = want
    with open(state_path, 'w') as f:
        json.dump(state, f)
    print(f'SUBSTITUTE   {base} -> version {have} from {url.split("/")[2]}')
