/*
 * Swiftify, a spotify player for desktop
 * Copyright (C) 2026  shred0s
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "soloist/ListeningPorts.h"

#include <vector>

#if defined(Q_OS_MACOS)
#include <arpa/inet.h>
#include <libproc.h>
#include <sys/proc_info.h>
#elif defined(Q_OS_LINUX)
#include <QDir>
#include <QFile>
#include <QSet>

#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#endif

namespace swiftify {

#if defined(Q_OS_MACOS)

QList<quint16> listeningTcpPorts(qint64 pid)
{
    QList<quint16> ports;
    const int bytes = ::proc_pidinfo(int(pid), PROC_PIDLISTFDS, 0, nullptr, 0);
    if (bytes <= 0) {
        return ports;
    }
    // room for a few opened meanwhile
    std::vector<proc_fdinfo> files(size_t(bytes) / sizeof(proc_fdinfo) + 16);
    const int filled = ::proc_pidinfo(int(pid), PROC_PIDLISTFDS, 0, files.data(), int(files.size() * sizeof(proc_fdinfo)));
    files.resize(filled > 0 ? size_t(filled) / sizeof(proc_fdinfo) : 0);
    for (const proc_fdinfo &file : files) {
        if (file.proc_fdtype != PROX_FDTYPE_SOCKET) {
            continue;
        }
        socket_fdinfo socket{};
        if (::proc_pidfdinfo(int(pid), file.proc_fd, PROC_PIDFDSOCKETINFO, &socket, sizeof(socket)) != sizeof(socket)) {
            continue;
        }
        if (socket.psi.soi_kind == SOCKINFO_TCP && socket.psi.soi_proto.pri_tcp.tcpsi_state == TSI_S_LISTEN) {
            const quint16 port = ntohs(quint16(socket.psi.soi_proto.pri_tcp.tcpsi_ini.insi_lport));
            if (!ports.contains(port)) {
                ports << port;
            }
        }
    }
    return ports;
}

#elif defined(Q_OS_LINUX)

QList<quint16> listeningTcpPorts(qint64 pid)
{
    // the process's sockets by inode, from its open files
    QSet<QString> inodes;
    const QString fdDirectory = QStringLiteral("/proc/%1/fd").arg(pid);
    for (const QString &name : QDir(fdDirectory).entryList(QDir::System | QDir::NoDotAndDotDot)) {
        // "socket:[inode]", which is no path for qt to resolve
        char link[64]{};
        const ssize_t length = ::readlink(QFile::encodeName(fdDirectory + u'/' + name).constData(), link, sizeof(link) - 1);
        const QByteArray target(link, length > 0 ? length : 0);
        if (target.startsWith("socket:[") && target.endsWith(']')) {
            inodes.insert(QString::fromLatin1(target.mid(8).chopped(1)));
        }
    }
    QList<quint16> ports;
    // the tables of the process's own network namespace
    for (const char *table : {"tcp", "tcp6"}) {
        QFile file(QStringLiteral("/proc/%1/net/%2").arg(pid).arg(QLatin1StringView(table)));
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            continue;
        }
        file.readLine(); // the heading
        while (!file.atEnd()) {
            // sl local_address rem_address st tx_queue:rx_queue tr:tm->when retrnsmt uid timeout inode
            const QList<QByteArray> fields = file.readLine().simplified().split(' ');
            if (fields.size() < 10 || fields.at(3) != "0A" || !inodes.contains(QString::fromLatin1(fields.at(9)))) {
                continue;
            }
            bool ok = false;
            const quint16 port = quint16(fields.at(1).split(':').value(1).toUInt(&ok, 16));
            if (ok && !ports.contains(port)) {
                ports << port;
            }
        }
    }
    return ports;
}

#elif defined(Q_OS_WIN)

namespace {

template <typename Table, typename Row>
void collect(ULONG family, qint64 pid, QList<quint16> &ports)
{
    ULONG bytes = 0;
    std::vector<char> buffer;
    DWORD result = ERROR_INSUFFICIENT_BUFFER;
    // the table may grow between asking its size and reading it
    for (int attempt = 0; attempt < 3 && result == ERROR_INSUFFICIENT_BUFFER; ++attempt) {
        buffer.resize(bytes);
        result = ::GetExtendedTcpTable(buffer.empty() ? nullptr : buffer.data(), &bytes, FALSE, family,
                                       TCP_TABLE_OWNER_PID_LISTENER, 0);
    }
    if (result != NO_ERROR) {
        return;
    }
    const auto *table = reinterpret_cast<const Table *>(buffer.data());
    for (DWORD index = 0; index < table->dwNumEntries; ++index) {
        const Row &row = table->table[index];
        if (row.dwOwningPid == DWORD(pid)) {
            const quint16 port = ntohs(u_short(row.dwLocalPort));
            if (!ports.contains(port)) {
                ports << port;
            }
        }
    }
}

} // namespace

QList<quint16> listeningTcpPorts(qint64 pid)
{
    QList<quint16> ports;
    collect<MIB_TCPTABLE_OWNER_PID, MIB_TCPROW_OWNER_PID>(AF_INET, pid, ports);
    collect<MIB_TCP6TABLE_OWNER_PID, MIB_TCP6ROW_OWNER_PID>(AF_INET6, pid, ports);
    return ports;
}

#else

QList<quint16> listeningTcpPorts(qint64)
{
    return {};
}

#endif

} // namespace swiftify
