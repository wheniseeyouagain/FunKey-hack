#!/bin/sh

# Add local path to init scripts
sed -i '3iexport PATH=/sbin:/usr/sbin:/bin:/usr/bin:/usr/local/sbin:/usr/local/bin' ${TARGET_DIR}/etc/init.d/rcK
sed -i '3iexport PATH=/sbin:/usr/sbin:/bin:/usr/bin:/usr/local/sbin:/usr/local/bin' ${TARGET_DIR}/etc/init.d/rcS

# Remove log daemon init scripts since they are loaded from inittab
rm -f ${TARGET_DIR}/etc/init.d/S01syslogd ${TARGET_DIR}/etc/init.d/S02klogd

# Remove dhcp lib dir/link and link to /tmp
# Do not use a trailing slash with rm -rf here, otherwise an existing
# symlink would be dereferenced and host /tmp could be affected.
rm -rf ${TARGET_DIR}/var/lib/dhcp
ln -sfn /tmp ${TARGET_DIR}/var/lib/dhcp

# Remove dhcpcd dir/link and link to /tmp
mkdir -p ${TARGET_DIR}/var/db
rm -rf ${TARGET_DIR}/var/db/dhcpcd
ln -sfn /tmp ${TARGET_DIR}/var/db/dhcpcd

# Redirect dropbear keys to /tmp
rm -rf ${TARGET_DIR}/etc/dropbear
ln -sfn /tmp ${TARGET_DIR}/etc/dropbear

# Change dropbear init sequence
mv ${TARGET_DIR}/etc/init.d/S50dropbear ${TARGET_DIR}/etc/init.d/S42dropbear
# Bundle optional libretro cores from repository into target image.
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
CORES_SRC_DIR="${SCRIPT_DIR}/libretro-cores"
CORES_DST_DIR="${TARGET_DIR}/usr/games"

if [ -d "${CORES_SRC_DIR}" ]; then
	install -d -m 0755 "${CORES_DST_DIR}"
	for core in "${CORES_SRC_DIR}"/*.so; do
		if [ -f "${core}" ]; then
			install -m 0755 "${core}" "${CORES_DST_DIR}/"
		fi
	done
fi
