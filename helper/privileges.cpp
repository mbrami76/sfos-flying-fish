// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006
#include "privileges.h"

#include <cstring>
#include <grp.h>
#include <linux/capability.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

#include "service.h"

namespace flyingfish {

namespace {

struct Capabilities {
    __user_cap_header_struct header;
    __user_cap_data_struct data[_LINUX_CAPABILITY_U32S_3];

    Capabilities()
    {
        std::memset(this, 0, sizeof *this);
        header.version = _LINUX_CAPABILITY_VERSION_3;
    }
    bool read() { return syscall(SYS_capget, &header, data) == 0; }
    bool write() { return syscall(SYS_capset, &header, data) == 0; }
    bool effective(int cap) const { return data[cap / 32].effective & (1u << (cap % 32)); }
    bool none() const
    {
        for (int i = 0; i < _LINUX_CAPABILITY_U32S_3; ++i)
            if (data[i].effective || data[i].permitted || data[i].inheritable) return false;
        return true;
    }
};

} // namespace

int dropPrivileges(const std::string &uinputGroup)
{
    Capabilities caps;
    if (!caps.read()) return 4;
    const group *found = getgrnam(uinputGroup.c_str());
    const gid_t wanted = found ? found->gr_gid : gid_t(-1);
    if (caps.effective(CAP_SETGID)) {
        if (!found) return 1;
        if (setgroups(1, &wanted) != 0) return 2;
    }
    if (caps.effective(CAP_SETPCAP)) {
        // prctl answers -1 past the last capability the kernel knows.
        for (int cap = 0; prctl(PR_CAPBSET_READ, cap, 0, 0, 0) >= 0; ++cap)
            if (prctl(PR_CAPBSET_READ, cap, 0, 0, 0) == 1 && prctl(PR_CAPBSET_DROP, cap, 0, 0, 0) != 0)
                return 3;
    }
#ifdef PR_CAP_AMBIENT
    prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0);
#endif
    Capabilities nothing;
    if (!nothing.write() || !caps.read() || !caps.none()) return 4;

    const int count = getgroups(0, 0);
    if (count < 0) return 5;
    std::vector<gid_t> list(size_t(count) + 1);
    const int got = getgroups(count, list.data());
    if (got != count) return 5;
    const std::vector<uint32_t> groups(list.begin(), list.begin() + got);
    return service::onlyGroups(groups, getegid(), wanted) ? 0 : 5;
}

} // namespace flyingfish
