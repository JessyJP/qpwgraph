#!/usr/bin/env python3
"""Build native Linux packages from the current working source tree."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def run(args, **kwargs):
    print('+ ' + shlex.join(map(str, args)), flush=True)
    return subprocess.run(list(map(str, args)), check=True, **kwargs)


def system_info(path=Path('/etc/os-release')):
    values = {}
    for line in path.read_text().splitlines():
        if '=' in line and not line.startswith('#'):
            key, value = line.split('=', 1)
            parts = shlex.split(value)
            values[key] = parts[0] if parts else ''
    return values


def native_format(info):
    # Prefer the actual distribution before looking at its ancestry.
    for name in [info.get('ID', ''), *info.get('ID_LIKE', '').split()]:
        if name in ('debian', 'ubuntu', 'linuxmint', 'pop'):
            return 'deb'
        if name in ('fedora', 'rhel', 'centos', 'rocky', 'almalinux', 'opensuse',
                    'opensuse-leap', 'opensuse-tumbleweed', 'sles', 'suse'):
            return 'rpm'
        if name in ('arch', 'manjaro', 'endeavouros'):
            return 'arch'
    raise ValueError('Unsupported distribution: ' + info.get('ID', 'unknown'))


def install_command(fmt, artifact, info):
    if fmt == 'deb':
        return ['apt', 'install', str(artifact)]
    if fmt == 'arch':
        return ['pacman', '-U', str(artifact)]
    names = [info.get('ID', ''), *info.get('ID_LIKE', '').split()]
    return ['zypper' if any('suse' in n for n in names) else 'dnf',
            'install', str(artifact)]


def require_tools(names, hint):
    missing = [name for name in names if not shutil.which(name)]
    if missing:
        raise ValueError('Missing tools: ' + ', '.join(missing) + '. ' + hint)


def snapshot(destination):
    # Includes untracked, non-ignored additions as well as edited tracked files.
    names = subprocess.check_output(
        ['git', '-C', str(ROOT), 'ls-files', '-z', '--cached', '--others',
         '--exclude-standard']).decode().split('\0')
    for name in dict.fromkeys(names):
        if not name:
            continue
        path = Path(name)
        if any(p in ('.git', 'local-test', '__pycache__') for p in path.parts):
            continue
        if path.parts[0].startswith('build') or path.suffix == '.pyc':
            continue
        source = ROOT / path
        if not source.is_file() and not source.is_symlink():
            continue
        target = destination / path
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target, follow_symlinks=False)


def package_revisions(version, release, source):
    # Keep local rebuilds newer than the upstream packaging revision too.
    changelog = (source / 'debian/changelog').read_text()
    deb = re.match(r'qpwgraph \(([^)]+)\)', changelog)
    prefix = version + '-'
    deb_base = deb.group(1)[len(prefix):] if deb and deb.group(1).startswith(prefix) else '1'
    deb_base = re.sub(r'\+local[0-9]+$', '', deb_base)
    spec = (source / 'rpm/qpwgraph.spec').read_text()
    rpm_version = re.search(r'^Version:\s*(\S+)', spec, re.M)
    rpm_release = re.search(r'^Release:\s*([0-9.]+)\s*$', spec, re.M)
    rpm_base = rpm_release.group(1) if rpm_version and rpm_version.group(1) == version and rpm_release else '1'
    return f'{deb_base}+local{release}', f'{rpm_base}.local{release}'


def build(fmt, jobs, release, info):
    if fmt != native_format(info):
        raise ValueError(f'{fmt} requires its native distribution; this host uses {native_format(info)}. No binary conversion is performed.')
    if os.geteuid() == 0:
        raise ValueError('Build as a normal user; only the installation step uses sudo.')
    tools = {
        'deb': (['dpkg-buildpackage', 'dpkg-deb', 'dh', 'fakeroot'],
                'Install debhelper, dpkg-dev, fakeroot and the Build-Depends in debian/control.'),
        'rpm': (['rpmbuild'], 'Install rpm-build and the BuildRequires in rpm/qpwgraph-local.spec.'),
        'arch': (['makepkg', 'pacman', 'zstd'], 'Install base-devel and the depends/makedepends in packaging/arch/PKGBUILD.'),
    }
    require_tools(['git', 'cmake', 'c++', 'pkg-config', *tools[fmt][0]], tools[fmt][1])
    version_match = re.search(r'\bVERSION\s+(\d+\.\d+\.\d+)', (ROOT / 'CMakeLists.txt').read_text())
    if not version_match:
        raise ValueError('Cannot read the numeric project version.')
    version = version_match.group(1)
    work_root = ROOT / 'local-test/packaging' / fmt
    output = ROOT / 'local-test/packages' / fmt
    work_root.mkdir(parents=True, exist_ok=True)
    output.mkdir(parents=True, exist_ok=True)
    # Unique jobs prevent stale artifacts from ever being selected for install.
    work = Path(tempfile.mkdtemp(prefix='build-', dir=work_root))
    source = work / f'qpwgraph-{version}'
    source.mkdir()
    snapshot(source)
    deb_revision, rpm_revision = package_revisions(version, release, source)
    env = os.environ.copy()
    env['CMAKE_BUILD_PARALLEL_LEVEL'] = str(jobs)
    if fmt == 'deb':
        changelog = source / 'debian/changelog'
        changelog.write_text(
            f'qpwgraph ({version}-{deb_revision}) unstable; urgency=low\n\n'
            '  * Local build of the current working source tree.\n\n'
            ' -- Local Builder <builder@localhost>  ' +
            subprocess.check_output(['date', '-R'], text=True).strip() + '\n\n' + changelog.read_text())
        env['DEB_BUILD_OPTIONS'] = f'parallel={jobs}'
        run(['dpkg-buildpackage', '-b', '-us', '-uc'], cwd=source, env=env)
        artifacts = list(work.glob('qpwgraph_*.deb'))
    else:
        archive = work / f'qpwgraph-{version}.tar.gz'
        with tarfile.open(archive, 'w:gz') as tar:
            tar.add(source, arcname=source.name)
        if fmt == 'rpm':
            for folder in ('BUILD', 'BUILDROOT', 'RPMS', 'SOURCES', 'SPECS', 'SRPMS'):
                (work / folder).mkdir()
            shutil.copy2(archive, work / 'SOURCES' / archive.name)
            run(['rpmbuild', '-bb', '--define', f'_topdir {work}',
                 '--define', f'local_version {version}', '--define', f'local_release {rpm_revision}',
                 '--define', f'_smp_mflags -j{jobs}',
                 source / 'rpm/qpwgraph-local.spec'], env=env)
            artifacts = [p for p in (work / 'RPMS').rglob('qpwgraph-*.rpm')
                         if not any(s in p.name for s in ('-debuginfo-', '-debugsource-'))]
        else:
            recipe_dir = work / 'arch'
            recipe_dir.mkdir()
            recipe = (source / 'packaging/arch/PKGBUILD').read_text()
            recipe = recipe.replace('@VERSION@', version).replace('@RELEASE@', release)
            recipe = recipe.replace('@SHA256@', hashlib.sha256(archive.read_bytes()).hexdigest())
            (recipe_dir / 'PKGBUILD').write_text(recipe)
            shutil.copy2(archive, recipe_dir / archive.name)
            env['MAKEFLAGS'] = f'-j{jobs}'
            # Dependencies must already be installed; makepkg never invokes sudo.
            run(['makepkg', '--cleanbuild', '--noconfirm', '--check', '--nosign',
                 f'PKGDEST={recipe_dir}', f'SRCDEST={recipe_dir}',
                 f'BUILDDIR={recipe_dir}', f'LOGDEST={recipe_dir}',
                 'PKGEXT=.pkg.tar.zst', f'MAKEFLAGS=-j{jobs}'], cwd=recipe_dir, env=env)
            artifacts = list(recipe_dir.glob('qpwgraph-*.pkg.tar.zst'))
    if len(artifacts) != 1:
        raise ValueError(f'Expected one application package, found {len(artifacts)} in {work}')
    artifact = output / artifacts[0].name
    shutil.copy2(artifacts[0], artifact)
    print(f'Package: {artifact}', flush=True)
    return artifact


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('package', 'install'))
    parser.add_argument('--format', choices=('auto', 'deb', 'rpm', 'arch'), default='auto')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--release', default='1')
    args = parser.parse_args()
    try:
        if args.jobs < 1 or not re.fullmatch(r'[1-9][0-9]*', args.release):
            raise ValueError('JOBS and PACKAGE_RELEASE must be positive integers.')
        info = system_info()
        fmt = native_format(info) if args.format == 'auto' else args.format
        if args.action == 'install':
            # Check installer availability before spending time compiling.
            require_tools([install_command(fmt, Path('/unused'), info)[0], 'sudo'],
                          'Use the native package manager with sudo installed.')
        artifact = build(fmt, args.jobs, args.release, info)
        if args.action == 'install':
            run(['sudo', *install_command(fmt, artifact, info)])
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        print(f'Packaging error: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
