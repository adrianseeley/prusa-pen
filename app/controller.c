// SPDX-License-Identifier: GPL-3.0-or-later
// One nonblocking serial connection, one command awaiting acknowledgement.
// No background queue of clicks. Stop bypasses the normal request sequence.
#include "controller.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void status(Controller *c, State state, const char *message) {
    c->state = state;
    snprintf(c->status, sizeof c->status, "%s", message);
    ++c->revision;
}

static void invalidate(Controller *c) {
    c->homed = c->referenced = false;
    c->idle_limit = 0;
}

static void fault(Controller *c, const char *why) {
    invalidate(c);
    c->op = NONE;
    status(c, FAULT, why);
}

void controller_init(Controller *c) {
    *c = (Controller){.fd = -1};
    status(c, OFFLINE, "Connect to check the firmware. No movement on connection.");
}

void controller_disconnect(Controller *c) {
    if (c->fd >= 0) close(c->fd);
    unsigned revision = c->revision;
    controller_init(c);
    c->revision = revision + 1;
}

static void lost(Controller *c) {
    controller_disconnect(c);
    status(c, OFFLINE, "USB lost. If motion continues, switch off printer power.");
}

bool controller_connect(Controller *c, const char *device) {
    if (c->fd >= 0 || !device) return false;
    int fd = open(device, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        status(c, OFFLINE, "Cannot open USB. Check the cable and close other serial apps.");
        return false;
    }
    struct termios options;
    if (ioctl(fd, TIOCEXCL) < 0 || tcgetattr(fd, &options) < 0) goto failed;
    cfmakeraw(&options);
    options.c_cflag |= CLOCAL | CREAD;
    options.c_cflag &= ~(CSTOPB | CRTSCTS);
    options.c_cc[VMIN] = options.c_cc[VTIME] = 0;
    if (cfsetspeed(&options, B115200) || tcsetattr(fd, TCSANOW, &options)) goto failed;
    c->fd = fd;
    c->deadline = now() + 3.0; // Opening an Einsy port may reset the controller.
    status(c, BOOT, "Waiting for the controller to start…");
    return true;
failed:
    close(fd);
    status(c, OFFLINE, "Could not configure USB at 115200 baud.");
    return false;
}

static bool send_line(Controller *c, const char *line) {
    char packet[64];
    int n = snprintf(packet, sizeof packet, "%s\n", line);
    ssize_t written;
    do written = write(c->fd, packet, (size_t)n);
    while (written < 0 && errno == EINTR);
    return written == n;
}

void controller_stop(Controller *c) {
    if (c->fd < 0 || !c->identity || c->state == HALTED) return;
    // No acknowledgement, timer or modal dialog may delay M112.
    bool sent = send_line(c, "M112");
    invalidate(c);
    c->op = NONE;
    c->length = 0;
    status(c, HALTED, sent ? "Stop sent. Check motion and reset the board before reconnecting."
                           : "Stop failed. Switch off printer power now.");
}

static void issue(Controller *c) {
    const char *cmd = c->request[c->current];
    if (!send_line(c, cmd)) {
        fault(c, "USB write failed. Check motion and use the power switch if needed.");
        return;
    }
    c->deadline = now() + (!strcmp(cmd, "G28 X Y") ? 60 : 10);
    c->got_position = false;
    ++c->revision;
}

bool controller_can_jog(const Controller *c, int axis, double delta) {
    static const double limit[] = {250, 210, 10};
    if (c->state != READY || !c->homed || axis < 0 || axis > 2 ||
        (axis == 2 && !c->referenced) || !isfinite(delta) ||
        fabs(delta) < 0.001 || fabs(delta) > 10) return false;
    double dest = c->xyz[axis] + delta;
    return dest >= -0.00001 && dest <= limit[axis] + 0.00001;
}

bool controller_run(Controller *c, Operation op, int axis, double value) {
    if (c->state != READY) return false;
    memset(c->request, 0, sizeof c->request);
    c->current = 0;
    const char *msg;
    switch (op) {
        case HOME:
            invalidate(c);
            strcpy(c->request[0], "G90");
            strcpy(c->request[1], "G28 X Y");
            strcpy(c->request[2], "M400");
            strcpy(c->request[3], "M114");
            msg = "Homing X and Y. Z stays in place.";
            break;
        case JOG:
            if (!controller_can_jog(c, axis, value)) return false;
            c->target = fmax(0, c->xyz[axis] + value);
            c->axis = axis;
            snprintf(c->request[0], sizeof c->request[0], "G1 %c%.3f F%d",
                     "XYZ"[axis], c->target, axis == 2 ? 120 : 1200);
            strcpy(c->request[1], "M400");
            strcpy(c->request[2], "M114");
            msg = "Moving…";
            break;
        case SET_Z:
            if (!c->homed || !isfinite(value) || value < 0 || value > 10) return false;
            c->target = value;
            c->axis = 2;
            snprintf(c->request[0], sizeof c->request[0], "G92 Z%.3f", value);
            strcpy(c->request[1], "M114");
            msg = "Setting the current pen height…";
            break;
        case POSITION:
            strcpy(c->request[0], "M114");
            msg = "Reading position…";
            break;
        case RELEASE:
            invalidate(c);
            strcpy(c->request[0], "M84");
            msg = "Releasing motors…";
            break;
        default: return false;
    }
    c->op = op;
    status(c, BUSY, msg);
    issue(c);
    return c->state == BUSY;
}

static void acknowledge(Controller *c) {
    if (c->state == IDENTIFY) {
        if (!c->identity || !c->emergency_parser) {
            fault(c, "Expected PrusaPen-ManualZ with emergency parsing. Motion locked.");
            return;
        }
        status(c, READY, "Clear the pen and carriage path. Homing X and Y will not lift Z.");
        return;
    }
    if (!strcmp(c->request[c->current], "M114") && !c->got_position) {
        fault(c, "Position missing. Disconnect and check the machine.");
        return;
    }
    if (++c->current < 4 && c->request[c->current][0]) {
        issue(c);
        return;
    }
    if ((c->op == JOG || c->op == SET_Z) && fabs(c->xyz[c->axis] - c->target) > 0.015) {
        fault(c, "Position differs from target. Check the machine before reconnecting.");
        return;
    }
    if (c->op == HOME) c->homed = true;
    if (c->op == SET_Z) c->referenced = true;
    if (c->op == HOME || c->op == JOG) c->idle_limit = now() + 55;
    const char *msg = c->op == RELEASE ? "Motors released. Home X and Y before jogging."
                    : !c->homed ? "Home X and Y before jogging."
                    : !c->referenced ? "X and Y ready. Set the measured pen height to enable Z."
                    : "Ready to jog. Positions are reported by the controller.";
    c->op = NONE;
    status(c, READY, msg);
}

static void receive(Controller *c, const char *s) {
    if (c->state == HALTED || c->state == FAULT || !*s) return;
    if (!strcmp(s, "start") || !strncasecmp(s, "Error", 5) ||
        !strncasecmp(s, "Resend", 6) || !strncasecmp(s, "rs ", 3) ||
        !strncmp(s, "!!", 2) || strstr(s, "Unknown command") || strstr(s, "Printer halted") ||
        strstr(s, "Homing Failed") || strstr(s, "Printer stopped") ||
        (strstr(s, "Home ") && strcasestr(s, " first"))) {
        fault(c, !strcmp(s, "start") ? "Controller restarted. Disconnect and reconnect." :
                                      "Firmware error. Check motion and the machine before reconnecting.");
        return;
    }
    if (c->state != BUSY && c->state != IDENTIFY) return;
    if (c->state == IDENTIFY) {
        const char *count = strstr(s, " EXTRUDER_COUNT:");
        if (count) count += strlen(" EXTRUDER_COUNT:");
        if (!strncmp(s, "FIRMWARE_NAME:Marlin ", 21) &&
            strstr(s, " MACHINE_TYPE:PrusaPen-ManualZ ") && count &&
            count[0] == '0' && (!count[1] || count[1] == ' ')) c->identity = true;
        if (!strcmp(s, "Cap:EMERGENCY_PARSER:1")) c->emergency_parser = true;
    } else if (!strcmp(c->request[c->current], "M114")) {
        double x, y, z;
        int end = 0;
        if (sscanf(s, "X:%lf Y:%lf Z:%lf%n", &x, &y, &z, &end) == 3 &&
            (!s[end] || s[end] == ' ' || s[end] == '\t') &&
            isfinite(x) && isfinite(y) && isfinite(z) &&
            x >= 0 && x <= 250 && y >= -4 && y <= 210 && z >= 0 && z <= 10) {
            c->xyz[0] = x; c->xyz[1] = y; c->xyz[2] = z;
            c->got_position = true;
        }
    }
    if (!strcmp(s, "ok") || !strncmp(s, "ok ", 3)) acknowledge(c);
}

void controller_poll(Controller *c) {
    if (c->fd < 0) return;
    if (c->state == BOOT && now() >= c->deadline) {
        if (tcflush(c->fd, TCIFLUSH)) { lost(c); return; }
        status(c, IDENTIFY, "Checking firmware and emergency parser…");
        c->current = 0;
        strcpy(c->request[0], "M115");
        issue(c);
    }
    struct pollfd p = {.fd = c->fd, .events = POLLIN};
    int ready = poll(&p, 1, 0);
    if ((ready < 0 && errno != EINTR) || (p.revents & (POLLHUP | POLLERR | POLLNVAL))) {
        lost(c);
        return;
    }
    if (p.revents & POLLIN) {
        char buffer[2048];
        ssize_t n = read(c->fd, buffer, sizeof buffer);
        if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN)) { lost(c); return; }
        for (ssize_t i = 0; i < n && c->state != BOOT && c->state != HALTED && c->state != FAULT; ++i) {
            if (buffer[i] == 0) { fault(c, "Invalid serial data. Reconnect."); return; }
            if (buffer[i] == '\r') continue;
            if (buffer[i] == '\n') {
                c->line[c->length] = 0;
                c->length = 0;
                receive(c, c->line);
            } else if (c->length < sizeof c->line - 1)
                c->line[c->length++] = buffer[i];
            else { fault(c, "Invalid serial data. Reconnect."); return; }
        }
    }
    if ((c->state == IDENTIFY || c->state == BUSY) && now() >= c->deadline)
        fault(c, "USB timeout. Check motion and use the power switch if needed.");
    // Firmware releases idle steppers at 60 s and forgets their home positions.
    if (c->state == READY && c->homed && now() >= c->idle_limit) {
        invalidate(c);
        status(c, READY, "Idle timeout. Home X and Y again before jogging.");
    }
}
