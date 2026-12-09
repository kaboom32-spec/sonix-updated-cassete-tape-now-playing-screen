#!/usr/bin/env python3
"""Rebuild a HiBy R1 .upt (an ISO 9660 OTA package) around a new rootfs.

  repack_upt.py unpack BASE.upt WORKDIR        -> WORKDIR/rootfs.squashfs, WORKDIR/pkg_template/...
  repack_upt.py package WORKDIR NEW.squashfs OUT_DIR   -> OUT_DIR/ (the files to put in the ISO)
  repack_upt.py verify PACKAGE.upt             -> checks the chunk and md5 chain of a finished .upt
"""
import hashlib, os, struct, sys

CHUNK = 524288


# ---- reading an ISO 9660 image with Rock Ridge names (no tools needed) ----
def read_iso(path):
    f = open(path, 'rb')

    def rd(lba, n):
        f.seek(lba * 2048)
        return f.read(n)

    pvd = rd(16, 2048)
    assert pvd[1:6] == b'CD001', 'not an ISO 9660 image'
    root = pvd[156:190]

    def rr_name(rec):
        nl = rec[32]
        off = 33 + nl + (1 if nl % 2 == 0 else 0)
        su, j, nm = rec[off:], 0, b''
        while j + 4 <= len(su):
            ln = su[j + 2]
            if ln < 4:
                break
            if su[j:j + 2] == b'NM':
                nm += su[j + 5:j + ln]
            j += ln
        return nm.decode() if nm else None

    files = {}

    def walk(lba, size, path):
        data, i = rd(lba, size), 0
        while i < len(data):
            l = data[i]
            if l == 0:
                i = (i // 2048 + 1) * 2048
                continue
            rec = data[i:i + l]
            i += l
            el = struct.unpack('<I', rec[2:6])[0]
            es = struct.unpack('<I', rec[10:14])[0]
            nl = rec[32]
            name = rec[33:33 + nl]
            if name in (b'\x00', b'\x01'):
                continue
            n = rr_name(rec) or name.decode('latin1')
            if rec[25] & 2:
                walk(el, es, path + n + '/')
            else:
                files[path + n] = rd(el, es)

    walk(struct.unpack('<I', root[2:6])[0], struct.unpack('<I', root[10:14])[0], '/')
    return files


def chunk_files(files, base):
    keys = sorted(k for k in files if k.startswith('/ota_v0/' + base + '.') and not k.startswith('/ota_v0/ota_'))
    return keys, [files[k] for k in keys]


def md5(b):
    return hashlib.md5(b).hexdigest()


# ---- writing the package: chunk names and md5 lists exactly as the recovery expects ----
def write_chunks(outdir, base, data):
    chunks = [data[i:i + CHUNK] for i in range(0, len(data), CHUNK)] or [b'']
    full = md5(data)
    sums = [md5(c) for c in chunks]
    d = os.path.join(outdir, 'ota_v0')
    os.makedirs(d, exist_ok=True)
    for i, c in enumerate(chunks):
        suffix = full if i == 0 else sums[i - 1]          # chunk 0: md5 of the whole; then the previous chunk's md5
        open(os.path.join(d, '%s.%04d.%s' % (base, i, suffix)), 'wb').write(c)
    open(os.path.join(d, 'ota_md5_%s.%s' % (base, full)), 'w').write('\n'.join(sums) + '\n')
    return len(data), full


def package(workdir, new_squashfs, outdir):
    files = read_iso(os.path.join(workdir, 'base.upt'))
    root_data = open(new_squashfs, 'rb').read()
    os.makedirs(outdir, exist_ok=True)
    # everything that is not the rootfs is carried over untouched
    for k, v in files.items():
        name = os.path.basename(k)
        if name.startswith('rootfs.squashfs.') or name.startswith('ota_md5_rootfs.squashfs.') or name == 'ota_update.in':
            continue
        dest = os.path.join(outdir, k.lstrip('/'))
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        open(dest, 'wb').write(v)
    size, full = write_chunks(outdir, 'rootfs.squashfs', root_data)
    upd = files['/ota_v0/ota_update.in'].decode().split('\n')
    out, in_rootfs = [], False
    for line in upd:
        if line.startswith('img_name='):
            in_rootfs = line.strip() == 'img_name=rootfs.squashfs'
        if in_rootfs and line.startswith('img_size='):
            line = 'img_size=%d' % size
        if in_rootfs and line.startswith('img_md5='):
            line = 'img_md5=%s' % full
        out.append(line)
    open(os.path.join(outdir, 'ota_v0', 'ota_update.in'), 'w').write('\n'.join(out))
    return size, full


def verify(path):
    files = read_iso(path)
    upd = files['/ota_v0/ota_update.in'].decode()
    ok = True
    for base in ('rootfs.squashfs', 'xImage'):
        keys, chunks = chunk_files(files, base)
        sums = [md5(c) for c in chunks]
        full = md5(b''.join(chunks))
        names_ok = keys[0].rsplit('.', 1)[1] == full and all(keys[i].rsplit('.', 1)[1] == sums[i - 1] for i in range(1, len(keys)))
        lst = [k for k in files if k.startswith('/ota_v0/ota_md5_' + base + '.')]
        list_ok = len(lst) == 1 and files[lst[0]].decode().split() == sums and lst[0].endswith(full)
        manifest_ok = ('img_md5=' + full) in upd and ('img_size=%d' % len(b''.join(chunks))) in upd
        print('%-16s chunks=%d  names:%s  md5list:%s  manifest:%s' % (base, len(chunks), names_ok, list_ok, manifest_ok))
        ok = ok and names_ok and list_ok and manifest_ok
    if '/ota_v0/ota_v0.ok' not in files:
        print('ota_v0.ok missing'); ok = False
    return ok


def unpack(base_upt, workdir):
    os.makedirs(workdir, exist_ok=True)
    files = read_iso(base_upt)
    open(os.path.join(workdir, 'base.upt'), 'wb').write(open(base_upt, 'rb').read()) if os.path.abspath(base_upt) != os.path.abspath(os.path.join(workdir, 'base.upt')) else None
    keys, chunks = chunk_files(files, 'rootfs.squashfs')
    data = b''.join(chunks)
    upd = files['/ota_v0/ota_update.in'].decode()
    assert ('img_md5=' + md5(data)) in upd, 'the base .upt is damaged (rootfs checksum does not match)'
    open(os.path.join(workdir, 'rootfs.squashfs'), 'wb').write(data)
    print('rootfs.squashfs: %d bytes' % len(data))


if __name__ == '__main__':
    cmd = sys.argv[1]
    if cmd == 'unpack':
        unpack(sys.argv[2], sys.argv[3])
    elif cmd == 'package':
        print('rootfs %d bytes, md5 %s' % package(sys.argv[2], sys.argv[3], sys.argv[4]))
    elif cmd == 'verify':
        sys.exit(0 if verify(sys.argv[2]) else 1)
