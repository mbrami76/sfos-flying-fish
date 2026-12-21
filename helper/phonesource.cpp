// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-005
#include "phonesource.h"

#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace flyingfish {

bool PhoneSource::read(const std::string &path, std::string *content)
{
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return false;
    content->clear();
    char buffer[4096];
    ssize_t n;
    while ((n = ::read(fd, buffer, sizeof buffer)) > 0 && content->size() < 65536) content->append(buffer, size_t(n));
    ::close(fd);
    return n >= 0;
}

bool PhoneSource::list(const std::string &path, std::vector<std::string> *names)
{
    DIR *folder = ::opendir(path.c_str());
    if (!folder) return false;
    names->clear();
    while (const dirent *entry = ::readdir(folder))
        if (entry->d_name[0] != '.') names->push_back(entry->d_name);
    ::closedir(folder);
    return true;
}

bool PhoneSource::space(const std::string &path, uint64_t *freeBytes, uint64_t *totalBytes)
{
    struct statvfs v;
    if (::statvfs(path.c_str(), &v) != 0) return false;
    *freeBytes = uint64_t(v.f_bavail) * v.f_frsize;
    *totalBytes = uint64_t(v.f_blocks) * v.f_frsize;
    return true;
}

bool PhoneSource::exists(const std::string &path)
{
    struct stat s;
    return ::stat(path.c_str(), &s) == 0;
}

std::vector<status::InterfaceAddress> PhoneSource::addresses()
{
    std::vector<status::InterfaceAddress> found;
    ifaddrs *list = 0;
    if (getifaddrs(&list) != 0) return found;
    for (ifaddrs *i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || !i->ifa_netmask) continue;
        const int family = i->ifa_addr->sa_family;
        if (family != AF_INET && family != AF_INET6) continue;
        status::InterfaceAddress a;
        a.name = i->ifa_name;
        a.v6 = family == AF_INET6;
        std::memset(a.address, 0, sizeof a.address);
        std::memset(a.mask, 0, sizeof a.mask);
        if (a.v6) {
            std::memcpy(a.address, &reinterpret_cast<const sockaddr_in6 *>(i->ifa_addr)->sin6_addr, 16);
            std::memcpy(a.mask, &reinterpret_cast<const sockaddr_in6 *>(i->ifa_netmask)->sin6_addr, 16);
        } else {
            std::memcpy(a.address, &reinterpret_cast<const sockaddr_in *>(i->ifa_addr)->sin_addr, 4);
            std::memcpy(a.mask, &reinterpret_cast<const sockaddr_in *>(i->ifa_netmask)->sin_addr, 4);
        }
        found.push_back(a);
    }
    freeifaddrs(list);
    return found;
}

} // namespace flyingfish
