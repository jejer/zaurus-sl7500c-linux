/*
 * fnkeys - Fn+1..6 special keys for Sharp SL-7500C.
 * Printed legends above number row:
 *   Fn+1 zoom-  Fn+2 zoom+  Fn+3 bright-  Fn+4 bright+
 *   Fn+5 vol-   Fn+6 vol+
 * Fn is KEY_F3 in corgi.c matrix; digits are KEY_1..KEY_6.
 * Listens on matrix-keypad evdev WITHOUT grabbing, so console,
 * yaft and tmux keep receiving keys (console keymap maps these
 * combos to VoidSymbol, so nothing is typed).
 * Zoom: bumps /tmp/term-font-level (0=8x16 80x30, 1=10x20 64x24,
 * 2=12x24 53x20, 3=14x28 45x17, 4=16x32 40x15) one step per press
 * and SIGTERMs yaft; the `term` wrapper relaunches
 * the matching yaft variant, tmux session survives.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <dirent.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <linux/input.h>
#include <sound/asound.h>

#define FN_KEYCODE 61 /* KEY_F3 in corgi.c */

#include <stdarg.h>
/* stdout is redirected to /tmp/fnkeys.log by init */
static void logf_(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	fflush(stdout);
}
#define LOG(...) logf_(__VA_ARGS__)

/* ---- tmux feedback (best effort) ---- */
static void tmux_msg(const char *msg)
{
	pid_t pid;
	if (access("/tmp/tmux-0/default", F_OK) != 0)
		return;
	pid = fork();
	if (pid == 0) {
		int fd = open("/dev/null", O_RDWR);
		if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); }
		setenv("HOME", "/root", 1);
		execl("/bin/tmux", "tmux", "display-message", msg, (char *)NULL);
		_exit(127);
	} else if (pid > 0) {
		int st;
		waitpid(pid, &st, 0);
	}
}

/* ---- brightness ---- */
static int read_int_file(const char *path, int *out)
{
	FILE *f = fopen(path, "r");
	if (!f) return -1;
	if (fscanf(f, "%d", out) != 1) { fclose(f); return -1; }
	fclose(f);
	return 0;
}

static int brightness_step(int delta)
{
	DIR *d = opendir("/sys/class/backlight");
	struct dirent *e;
	char path[256];
	int cur = -1, max = 47, next;
	if (!d) return -1;
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.') continue;
		snprintf(path, sizeof(path),
			 "/sys/class/backlight/%s/max_brightness", e->d_name);
		read_int_file(path, &max);
		snprintf(path, sizeof(path),
			 "/sys/class/backlight/%s/brightness", e->d_name);
		if (read_int_file(path, &cur) == 0)
			break;
		cur = -1;
	}
	closedir(d);
	if (cur < 0) { LOG("fnkeys: no backlight device\n"); return -1; }
	next = cur + delta;
	if (next < 1) next = 1;		/* never fully black: no trap */
	if (next > max) next = max;
	{
		FILE *f = fopen(path, "w");
		if (!f) { LOG("fnkeys: write %s: %s\n", path, strerror(errno)); return -1; }
		fprintf(f, "%d\n", next);
		fclose(f);
	}
	LOG("fnkeys: brightness %d -> %d (max %d)\n", cur, next, max);
	{
		char msg[64];
		snprintf(msg, sizeof(msg), "brightness %d/%d", next, max);
		tmux_msg(msg);
	}
	return 0;
}

/* ---- volume (ALSA Master Playback Volume, raw ioctls like wavplay) ---- */
static int volume_step(int delta)
{
	int fd, ok = -1;
	struct snd_ctl_elem_list list;
	struct snd_ctl_elem_id *ids = NULL;
	unsigned int i;

	fd = open("/dev/snd/controlC0", O_RDWR);
	if (fd < 0) { LOG("fnkeys: open controlC0: %s\n", strerror(errno)); return -1; }
	memset(&list, 0, sizeof(list));
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &list) < 0) goto out;
	ids = calloc(list.count ? list.count : 1, sizeof(*ids));
	{
		unsigned int n = list.count;
		memset(&list, 0, sizeof(list));
		list.space = n;
	}
	list.pids = ids;
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &list) < 0) goto out;

	for (i = 0; i < list.used; i++) {
		struct snd_ctl_elem_info info;
		struct snd_ctl_elem_value val;
		long cur, next, mn, mx;
		unsigned int j;
		if (strcmp((const char *)ids[i].name,
			   "Master Playback Volume") != 0)
			continue;
		memset(&info, 0, sizeof(info)); info.id = ids[i];
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) < 0) break;
		memset(&val, 0, sizeof(val)); val.id = ids[i];
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &val) < 0) break;
		cur = val.value.integer.value[0];
		mn = info.value.integer.min;
		mx = info.value.integer.max;
		next = cur + delta;
		if (next < mn) next = mn;
		if (next > mx) next = mx;
		for (j = 0; j < info.count && j < 128; j++)
			val.value.integer.value[j] = next;
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &val) < 0) break;
		LOG("fnkeys: volume %ld -> %ld (range %ld..%ld)\n",
		    cur, next, mn, mx);
		{
			char msg[64];
			snprintf(msg, sizeof(msg), "volume %ld/%ld", next, mx);
			tmux_msg(msg);
		}
		ok = 0;
		break;
	}
out:
	free(ids);
	close(fd);
	return ok;
}

/* ---- zoom ---- */
static const char *zoom_names[] = { "8x16 80x30", "10x20 64x24",
	"12x24 53x20", "14x28 45x17", "16x32 40x15" };
#define ZOOM_MAX 4

static int zoom_step(int delta)
{
	int level = 0, next, pid = -1;
	FILE *f;

	read_int_file("/tmp/term-font-level", &level);
	if (level < 0) level = 0;
	if (level > ZOOM_MAX) level = ZOOM_MAX;
	next = level + delta;
	if (next < 0) next = 0;
	if (next > ZOOM_MAX) next = ZOOM_MAX;
	if (next == level) {
		LOG("fnkeys: zoom already %s\n", zoom_names[level]);
		return 0;
	}
	f = fopen("/tmp/term-font-level", "w");
	if (f) { fprintf(f, "%d\n", next); fclose(f); }
	LOG("fnkeys: zoom %s -> %s\n", zoom_names[level], zoom_names[next]);
	{
		char msg[64];
		snprintf(msg, sizeof(msg), "font %d/5 %s", next + 1, zoom_names[next]);
		tmux_msg(msg);
	}
	/* Restart yaft if term is running; tmux session persists. */
	if (read_int_file("/tmp/yaft.pid", &pid) == 0 && pid > 1) {
		f = fopen("/tmp/term-zoom-restart", "w");
		if (f) { fputs("1\n", f); fclose(f); }
		if (kill(pid, SIGTERM) < 0)
			LOG("fnkeys: kill yaft %d: %s\n", pid, strerror(errno));
	}
	return 0;
}

/* ---- evdev ---- */
static int open_matrix_keypad(void)
{
	int i;
	for (i = 0; i < 16; i++) {
		char path[64], name[128] = "";
		int fd;
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(path, O_RDONLY);
		if (fd < 0) continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0 &&
		    strstr(name, "matrix-keypad")) {
			LOG("fnkeys: listening on %s (%s)\n", path, name);
			return fd;
		}
		close(fd);
	}
	return -1;
}

int main(void)
{
	int fd, fn_down = 0;
	struct input_event ev;

	/* single instance */
	{
		int pid = -1;
		if (read_int_file("/tmp/fnkeys.pid", &pid) == 0 && pid > 1 &&
		    kill(pid, 0) == 0) {
			LOG("fnkeys: already running pid %d\n", pid);
			return 0;
		}
		FILE *f = fopen("/tmp/fnkeys.pid", "w");
		if (f) { fprintf(f, "%d\n", getpid()); fclose(f); }
	}

	fd = open_matrix_keypad();
	if (fd < 0) {
		LOG("fnkeys: matrix-keypad not found\n");
		return 1;
	}
	LOG("fnkeys: Fn+1 zoom- Fn+2 zoom+ Fn+3 bright- Fn+4 bright+ "
	    "Fn+5 vol- Fn+6 vol+\n");

	for (;;) {
		ssize_t n = read(fd, &ev, sizeof(ev));
		if (n != (ssize_t)sizeof(ev)) {
			if (n < 0 && errno == EINTR) continue;
			LOG("fnkeys: read: %s\n", strerror(errno));
			sleep(1);
			close(fd);
			fd = open_matrix_keypad();
			if (fd < 0) return 1;
			fn_down = 0;
			continue;
		}
		if (ev.type != EV_KEY) continue;
		if (ev.code == FN_KEYCODE) {
			fn_down = (ev.value != 0);
			continue;
		}
		if (!fn_down || ev.value == 0) continue;
		/* ev.value: 1=press 2=autorepeat. Zoom on press only. */
		switch (ev.code) {
		case KEY_1: if (ev.value == 1) zoom_step(-1); break;
		case KEY_2: if (ev.value == 1) zoom_step(+1); break;
		case KEY_3: brightness_step(-4); break;
		case KEY_4: brightness_step(+4); break;
		case KEY_5: volume_step(-8); break;
		case KEY_6: volume_step(+8); break;
		default: break;
		}
	}
	return 0;
}
