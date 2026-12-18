/*
 * PS5 Volume Bridge - native PS5 launcher/manager title.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Store-installed title: starts the bundled volbridge.elf payload through the
 * local ELF loader (127.0.0.1:9021), waits for the settings server on
 * 127.0.0.1:8085, then opens the settings page in the PS5 browser. Opening
 * the app again while the bridge is already running just opens the settings
 * page. No console input is captured and no settings are stored in the app.
 */

#include <arpa/inet.h>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

extern "C"
{
int sceKernelDebugOutText(int channel, const char *text);
int sceKernelSendNotificationRequest(int device, void *request, std::size_t size,
                                     int blocking);
int sceKernelUsleep(unsigned int microseconds);
int sceSystemServiceLoadExec(const char *path, const char **arguments);
int sceSystemServiceLaunchWebBrowser(const char *uri, void *parameters);
int sceUserServiceInitialize(void *parameters);
int sceUserServiceTerminate(void);
}

namespace
{

constexpr const char *kPayloadPath = "/app0/assets/payload/volbridge.elf";
constexpr const char *kSettingsUrl = "http://127.0.0.1:8085/";
constexpr const char *kLogPath = "/download0/ps5vol-app.log";
constexpr int kLoaderPort = 9021;
constexpr int kSettingsPort = 8085;
constexpr int kConnectTimeoutMs = 500;
constexpr int kSendTimeoutMs = 10000;
constexpr int kServerWaitMs = 12000;
constexpr std::size_t kMaxPayloadBytes = 4u * 1024u * 1024u;

struct NotifyRequest
{
    char unused[45];
    char message[3075];
};

int g_log_fd = -1;

void log_line(const char *text)
{
    if (g_log_fd >= 0)
    {
        const std::size_t length = std::strlen(text);
        std::size_t written = 0;
        while (written < length)
        {
            const ssize_t result = write(g_log_fd, text + written, length - written);
            if (result <= 0)
                break;
            written += static_cast<std::size_t>(result);
        }
    }
    (void)sceKernelDebugOutText(0, text);
    std::fputs(text, stdout);
    std::fflush(stdout);
}

void log_step(const char *step, long value = 0)
{
    char line[256];
    std::snprintf(line, sizeof(line), "ps5vol-app: %s (%ld)\n", step, value);
    log_line(line);
}

void notify(const char *message)
{
    NotifyRequest request{};
    std::snprintf(request.message, sizeof(request.message), "%s", message);
    (void)sceKernelSendNotificationRequest(0, &request, sizeof(request), 0);
}

void open_log()
{
    (void)mkdir("/download0", 0755);
    g_log_fd = open(kLogPath, O_WRONLY | O_CREAT | O_APPEND, 0666);
}

int open_loopback(int port, int timeout_ms)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    timeval timeout{};
    timeout.tv_sec = timeout_ms / 1000;
    timeout.tv_usec = (timeout_ms % 1000) * 1000;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0)
    {
        const int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

bool port_answers(int port)
{
    const int fd = open_loopback(port, kConnectTimeoutMs);
    if (fd < 0)
        return false;
    close(fd);
    return true;
}

bool send_all(int fd, const char *data, std::size_t length)
{
    std::size_t sent = 0;
    while (sent < length)
    {
        const ssize_t result = send(fd, data + sent, length - sent, 0);
        if (result < 0 && errno == EINTR)
            continue;
        if (result <= 0)
            return false;
        sent += static_cast<std::size_t>(result);
    }
    return true;
}

bool load_and_send_payload()
{
    const int fd = open(kPayloadPath, O_RDONLY);
    if (fd < 0)
    {
        log_step("payload open failed", errno);
        return false;
    }
    char header[4] = {};
    if (read(fd, header, 4) != 4 || header[0] != 0x7f || header[1] != 'E' ||
        header[2] != 'L' || header[3] != 'F')
    {
        log_step("payload is not an ELF file", errno);
        close(fd);
        return false;
    }
    if (lseek(fd, 0, SEEK_SET) != 0)
    {
        close(fd);
        return false;
    }

    const int loader = open_loopback(kLoaderPort, kConnectTimeoutMs);
    if (loader < 0)
    {
        log_step("ELF loader connect failed", errno);
        close(fd);
        return false;
    }
    timeval timeout{};
    timeout.tv_sec = kSendTimeoutMs / 1000;
    timeout.tv_usec = (kSendTimeoutMs % 1000) * 1000;
    (void)setsockopt(loader, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    char buffer[16384];
    std::size_t total = 0;
    bool ok = true;
    for (;;)
    {
        const ssize_t count = read(fd, buffer, sizeof(buffer));
        if (count < 0)
        {
            if (errno == EINTR)
                continue;
            ok = false;
            break;
        }
        if (count == 0)
            break;
        total += static_cast<std::size_t>(count);
        if (total > kMaxPayloadBytes || !send_all(loader, buffer, static_cast<std::size_t>(count)))
        {
            ok = false;
            break;
        }
    }
    close(fd);
    if (ok)
        (void)shutdown(loader, SHUT_WR);
    if (close(loader) != 0)
        ok = false;
    log_step(ok ? "payload sent to loader" : "payload send failed", static_cast<long>(total));
    return ok;
}

bool wait_for_settings()
{
    for (int elapsed = 0; elapsed < kServerWaitMs; elapsed += 150)
    {
        if (port_answers(kSettingsPort))
            return true;
        (void)sceKernelUsleep(150000);
    }
    return port_answers(kSettingsPort);
}

int launch_browser()
{
    return sceSystemServiceLaunchWebBrowser(kSettingsUrl, nullptr);
}

[[noreturn]] void finish(int status)
{
    log_step("closing app", status);
    if (g_log_fd >= 0)
        close(g_log_fd);
    g_log_fd = -1;
    /* Returning from main or calling exit() is not reliable in a native
       title; ask system service to close the title and park if refused. */
    (void)sceSystemServiceLoadExec("exit", nullptr);
    for (;;)
        (void)sceKernelUsleep(1000000);
}

} // namespace

extern "C" [[noreturn]] void catchReturnFromMain(int status)
{
    (void)status;
    for (;;)
        (void)sceKernelUsleep(1000000);
}

__attribute__((constructor)) static void init_user_service()
{
    (void)sceUserServiceInitialize(nullptr);
}

__attribute__((destructor)) static void fini_user_service()
{
    sceUserServiceTerminate();
}

int main()
{
    open_log();
    log_line("ps5vol-app: start\n");

    if (!port_answers(kSettingsPort))
    {
        if (!load_and_send_payload())
        {
            notify("PS5 Volume Bridge: start etaHEN/elfldr on port 9021, then open this app again.");
            finish(1);
        }
        if (!wait_for_settings())
        {
            notify("PS5 Volume Bridge: the helper was sent but the settings page did not start. "
                   "Check /data/ps5vol/volbridge.log.");
            finish(1);
        }
    }
    else
    {
        log_step("bridge already running");
    }

    notify("PS5 Volume Bridge ready - opening settings.");
    log_step("opening settings browser");
    const int rc = launch_browser();
    log_step("browser launch returned", rc);
    if (rc != 0)
        notify("PS5 Volume Bridge is running, but the browser did not open. Use "
               "http://<PS5-IP>:8085/ or the Media tile.");
    finish(rc == 0 ? 0 : 1);
}
