# swap

Two-tier swap for low-RAM SBC boards: zram (compressed, in RAM) as the first
tier and an 8 GiB swap file on the disk as the overflow tier, so the NVMe
swap is only used once zram is full.

## What it does

- Swap file (`swap_file_path`, `swap_file_size`), enabled with
  `swap_file_priority` (default `-2`) and listed in `/etc/fstab` once.
  A negative priority is the kernel default and is not written to fstab.
- The filesystem of the swap directory is detected on the closest existing
  parent directory (`findmnt -T` of util-linux ≥ 2.38 exits with an error on
  a path that does not exist) and picks `tasks/fs/<fstype>/`; a filesystem
  without its own directory falls back to `tasks/fs/generic/`:
  - btrfs: the file lives in a dedicated subvolume (the parent directory of
    the file, `/swap` by default): a subvolume with an active swap file cannot
    be snapshotted, so the file must not stay in the root subvolume that
    snapper snapshots. The subvolume is created when the directory is not one
    yet. The file is created NOCOW (`truncate` → `chattr +C` → `dd`), as
    required for a swap file on btrfs.
  - everything else (ext4, xfs, f2fs, ...): `truncate` → `fallocate`, which
    is instant. When the filesystem does not support `fallocate` the file is
    filled with `dd` instead.
- Filesystems without swap file support fail the role before anything is
  written (`swap_unsupported_filesystems`): zfs (use a zvol instead),
  bcachefs and nilfs2 cannot host a swap file, tmpfs and ramfs would swap to
  RAM, overlay and squashfs are container and read-only filesystems, the
  network and FAT ones do not implement it.
- Filling the file with `dd` takes minutes on slow storage: the `dd` step runs
  with `async` (`swap_file_fill_timeout` seconds) so the run is not tied to
  the SSH session.
- zram via Armbian `armbian-zram-config`: `ENABLED=true` and
  `SWAP_ALGORITHM=lz4` in `/etc/default/armbian-zram-config`.
  When the active zram0 device uses another algorithm, it is recreated in
  place (`swapoff` → `reset` → `comp_algorithm` → `disksize` → `mem_limit`
  → `mkswap` → `swapon`) keeping its current size, memory limit and priority:
  `systemctl restart armbian-zram-config` would allocate a new zram device
  instead, the script has no `stop` handler. On hosts without the Armbian
  script the zram part is skipped.
- zswap is disabled (`/sys/module/zswap/parameters/enabled` = 0), it would
  sit in front of the disk swap instead of zram.

Size, memory limit and priority of zram0 are chosen by the Armbian script
at boot (defaults by RAM size, priority 5) and must stay above
`swap_file_priority` for zram to be used first.

An existing swap file is kept as is; when its size differs from
`swap_file_size` it is disabled and recreated. Removal (`tasks/remove.yml`)
disables and deletes the swap file with its fstab entry and the empty swap
directory; the zram settings stay.

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `swap_file_path` | `/swap/swapfile` | swap file path |
| `swap_file_size` | `8G` | swap file size, parsed by `human_to_bytes` (`8G`, `512M`, ...) |
| `swap_file_priority` | `-2` | swap priority of the file, must be below the zram priority |
| `swap_file_fill_timeout` | `3600` | `async` timeout for the `dd` fill, seconds |
| `swap_zram_algorithm` | `lz4` | `SWAP_ALGORITHM` for `armbian-zram-config`: the zram compression type, one of the algorithms in `/sys/block/zram0/comp_algorithm` (`lz4`, `lz4hc`, `zstd`, `lzo-rle`, ...) |
| `swap_unsupported_filesystems` | see `defaults/main.yml` | filesystems on which the role fails instead of creating a swap file |

## Dependencies

None.
