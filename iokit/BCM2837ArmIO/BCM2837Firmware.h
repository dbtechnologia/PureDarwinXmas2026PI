/*
 * BCM2837Firmware - reads a radio firmware file from /Library/Firmware/brcm,
 * where the image installs it (nix/image-contents.nix). The same way
 * PureDarwin's own radio drivers do it (PDQwx.cpp, fbsdkpi pdos_load_firmware):
 * wait for the root file system, then a plain vnode read in kernel context.
 * Blocks for up to kRootWaitSeconds, so only a driver's own thread may call it.
 */
#ifndef _BCM2837FIRMWARE_H
#define _BCM2837FIRMWARE_H

#include <IOKit/IOLib.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/param.h>
#include <sys/vnode.h>

extern "C" vnode_t vfs_rootvnode(void);

class BCM2837Firmware {
public:
	enum { kRootWaitSeconds = 180 };

	static bool waitForRoot(void)
	{
		for (int i = 0; i < kRootWaitSeconds * 100; i++) {
			vnode_t root = vfs_rootvnode();
			if (root != NULLVP) {
				vnode_put(root);
				return true;
			}
			IOSleep(10);
		}
		return false;
	}

	// On success the caller frees *data with IOFreeData(*data, *size).
	static int load(const char *name, uint32_t maxSize, uint8_t **data, uint32_t *size)
	{
		char path[MAXPATHLEN];
		vnode_t vp = NULLVP;
		uint8_t *buffer = NULL;
		uint32_t length = 0;

		*data = NULL;
		*size = 0;
		if (!waitForRoot()) {
			return ENOENT;
		}
		vfs_context_t ctx = vfs_context_create(NULL);
		if (ctx == NULL) {
			return ENOMEM;
		}
		snprintf(path, sizeof(path), "/Library/Firmware/brcm/%s", name);
		int error = vnode_open(path, FREAD, 0, 0, &vp, ctx);
		if (error == 0) {
			struct vnode_attr va;
			VATTR_INIT(&va);
			VATTR_WANTED(&va, va_data_size);
			error = vnode_getattr(vp, &va, ctx);
			if (error == 0 && (va.va_data_size == 0 || va.va_data_size > maxSize)) {
				error = EFBIG;
			}
			if (error == 0) {
				length = (uint32_t)va.va_data_size;
				buffer = (uint8_t *)IOMallocData(length);
				error = buffer != NULL ? 0 : ENOMEM;
			}
			if (error == 0) {
				int resid = 0;
				error = vn_rdwr(UIO_READ, vp, (caddr_t)buffer, (int)length, 0, UIO_SYSSPACE, 0,
				    vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
				if (error == 0 && resid != 0) {
					error = EIO;
				}
			}
			vnode_close(vp, FREAD, ctx);
		}
		vfs_context_rele(ctx);
		if (error != 0) {
			if (buffer != NULL) {
				IOFreeData(buffer, length);
			}
			return error;
		}
		*data = buffer;
		*size = length;
		return 0;
	}
};

#endif /* _BCM2837FIRMWARE_H */
