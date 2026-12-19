/*
 * wavplay - minimal WAV player for Sharp SL-7500C (PXA255 + WM8731).
 * Raw ALSA ioctls, no alsa-lib, static link. Based on toneplay.
 * Supports PCM16 WAV, mono or stereo, rates pxa2xx-i2s accepts
 * (8000/11025/16000/22050/44100/48000/96000). Mono is duplicated.
 * Usage: wavplay [-v volume0-127] [--no-mixer] file.wav
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <limits.h>
#include <sys/ioctl.h>
#include <sound/asound.h>

static volatile sig_atomic_t interrupted;
static void on_sigint(int sig) { (void)sig; interrupted = 1; }

/* ---- mixer ---- */
static int ctl_set(int fd, struct snd_ctl_elem_id *ids, unsigned int count,
		   const char *name, long v)
{
	unsigned int i, j;
	for (i = 0; i < count; i++) {
		struct snd_ctl_elem_info info;
		struct snd_ctl_elem_value val;
		if (strcmp((const char *)ids[i].name, name) != 0)
			continue;
		memset(&info, 0, sizeof(info)); info.id = ids[i];
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) < 0)
			return -1;
		memset(&val, 0, sizeof(val)); val.id = ids[i];
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &val) < 0)
			return -1;
		for (j = 0; j < info.count && j < 128; j++) {
			if (info.type == SNDRV_CTL_ELEM_TYPE_ENUMERATED)
				val.value.enumerated.item[j] = (unsigned int)v;
			else if (info.type == SNDRV_CTL_ELEM_TYPE_INTEGER64)
				val.value.integer64.value[j] = v;
			else
				val.value.integer.value[j] = v;
		}
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &val) < 0)
			return -1;
		printf("mixer '%s' = %ld\n", name, v);
		return 0;
	}
	fprintf(stderr, "wavplay: mixer control '%s' not found\n", name);
	return -1;
}

static int mixer_setup(long volume)
{
	int fd, ok = 1;
	struct snd_ctl_elem_list list;
	struct snd_ctl_elem_id *ids;

	fd = open("/dev/snd/controlC0", O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "wavplay: open controlC0: %s\n", strerror(errno));
		return -1;
	}
	memset(&list, 0, sizeof(list));
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &list) < 0) { close(fd); return -1; }
	ids = calloc(list.count ? list.count : 1, sizeof(*ids));
	{
		unsigned int n = list.count;
		memset(&list, 0, sizeof(list));
		list.space = n;
	}
	list.pids = ids;
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &list) < 0) {
		free(ids); close(fd); return -1;
	}
	if (ctl_set(fd, ids, list.used, "Output Mixer HiFi Playback Switch", 1) < 0)
		ok = 0;
	if (ctl_set(fd, ids, list.used, "Master Playback Volume", volume) < 0)
		ok = 0;
	ctl_set(fd, ids, list.used, "Jack Function", 0);
	ctl_set(fd, ids, list.used, "Speaker Function", 0);
	free(ids);
	close(fd);
	return ok ? 0 : -1;
}

/* ---- WAV ---- */
static uint32_t rd32(const unsigned char *p)
{ return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const unsigned char *p)
{ return p[0] | (p[1] << 8); }

struct wav {
	unsigned int rate, channels;
	long data_off;
	uint32_t data_len;
};

static int parse_wav(FILE *f, struct wav *w)
{
	unsigned char hdr[12], ch[8];
	int have_fmt = 0;

	if (fread(hdr, 1, 12, f) != 12 || memcmp(hdr, "RIFF", 4) ||
	    memcmp(hdr + 8, "WAVE", 4)) {
		fprintf(stderr, "wavplay: not a RIFF/WAVE file\n");
		return -1;
	}
	while (fread(ch, 1, 8, f) == 8) {
		uint32_t len = rd32(ch + 4);
		long pos = ftell(f);
		if (!memcmp(ch, "fmt ", 4)) {
			unsigned char fmt[16];
			if (len < 16 || fread(fmt, 1, 16, f) != 16)
				return -1;
			if (rd16(fmt) != 1 || rd16(fmt + 14) != 16) {
				fprintf(stderr, "wavplay: only PCM16 WAV supported\n");
				return -1;
			}
			w->channels = rd16(fmt + 2);
			w->rate = rd32(fmt + 4);
			have_fmt = 1;
			fseek(f, pos + len + (len & 1), SEEK_SET);
		} else if (!memcmp(ch, "data", 4)) {
			if (!have_fmt)
				return -1;
			w->data_off = pos;
			w->data_len = len;
			return 0;
		} else {
			fseek(f, pos + len + (len & 1), SEEK_SET);
		}
	}
	fprintf(stderr, "wavplay: no data chunk\n");
	return -1;
}

/* ---- PCM ---- */
static void hw_mask(struct snd_pcm_hw_params *p, int param, int val)
{
	struct snd_mask *m = &p->masks[param - SNDRV_PCM_HW_PARAM_FIRST_MASK];
	memset(m, 0, sizeof(*m));
	m->bits[val >> 5] = 1U << (val & 31);
}
static void hw_int(struct snd_pcm_hw_params *p, int param, unsigned int val)
{
	struct snd_interval *iv =
		&p->intervals[param - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
	iv->min = iv->max = val;
	iv->openmin = iv->openmax = iv->empty = 0;
	iv->integer = 1;
}

int main(int argc, char **argv)
{
	long volume = 110;
	int no_mixer = 0, i, fd, xruns = 0, mixer_rc = 0;
	const char *path = NULL;
	FILE *f;
	struct wav w = {0, 0, 0, 0};
	struct snd_pcm_hw_params hw;
	struct snd_pcm_sw_params sw;
	unsigned int period = 1024, periods = 4;
	uint32_t frames_left;
	int16_t inbuf[1024], outbuf[1024 * 2];
	struct sigaction sa;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-v") && i + 1 < argc)
			volume = strtol(argv[++i], NULL, 0);
		else if (!strcmp(argv[i], "--no-mixer"))
			no_mixer = 1;
		else if (argv[i][0] != '-')
			path = argv[i];
		else {
			fprintf(stderr, "usage: wavplay [-v vol] [--no-mixer] file.wav\n");
			return 2;
		}
	}
	if (!path || volume < 0 || volume > 127) {
		fprintf(stderr, "usage: wavplay [-v vol] [--no-mixer] file.wav\n");
		return 2;
	}
	f = fopen(path, "rb");
	if (!f) {
		fprintf(stderr, "wavplay: open %s: %s\n", path, strerror(errno));
		return 1;
	}
	if (parse_wav(f, &w) < 0 || (w.channels != 1 && w.channels != 2)) {
		fprintf(stderr, "wavplay: unsupported WAV (channels=%u)\n", w.channels);
		return 1;
	}
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_sigint;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	if (!no_mixer)
		mixer_rc = mixer_setup(volume);

	fd = open("/dev/snd/pcmC0D0p", O_WRONLY);
	if (fd < 0) {
		fprintf(stderr, "wavplay: open pcmC0D0p: %s\n", strerror(errno));
		return 1;
	}
	memset(&hw, 0, sizeof(hw));
	for (i = 0; i < (int)(sizeof(hw.masks) / sizeof(hw.masks[0])); i++)
		memset(&hw.masks[i], 0xff, sizeof(hw.masks[i]));
	for (i = 0; i < (int)(sizeof(hw.intervals) / sizeof(hw.intervals[0])); i++) {
		hw.intervals[i].min = 0;
		hw.intervals[i].max = UINT_MAX;
	}
	hw.rmask = ~0U;
	hw_mask(&hw, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	hw_mask(&hw, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
	hw_mask(&hw, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
	hw_int(&hw, SNDRV_PCM_HW_PARAM_CHANNELS, 2);
	hw_int(&hw, SNDRV_PCM_HW_PARAM_RATE, w.rate);
	hw_int(&hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, period);
	hw_int(&hw, SNDRV_PCM_HW_PARAM_PERIODS, periods);
	hw_int(&hw, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, period * periods);
	if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hw) < 0) {
		fprintf(stderr, "wavplay: HW_PARAMS rate=%u: %s\n", w.rate,
			strerror(errno));
		fprintf(stderr, "  supported rates: 8000/11025/16000/22050/44100/48000/96000\n");
		return 1;
	}
	memset(&sw, 0, sizeof(sw));
	sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
	sw.period_step = 1;
	sw.avail_min = period;
	sw.xfer_align = 1;
	sw.start_threshold = period;
	sw.stop_threshold = period * periods;
	sw.proto = SNDRV_PCM_VERSION;
	if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0 ||
	    ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0) {
		fprintf(stderr, "wavplay: SW_PARAMS/PREPARE: %s\n", strerror(errno));
		return 1;
	}

	frames_left = w.data_len / (2 * w.channels);
	printf("playing %s: %u Hz, %u ch, %.1f s (Ctrl-C to stop)\n",
	       path, w.rate, w.channels, (double)frames_left / w.rate);
	fflush(stdout);
	fseek(f, w.data_off, SEEK_SET);

	while (frames_left && !interrupted) {
		unsigned int chunk = period, got, off = 0, k;
		if (chunk > frames_left)
			chunk = frames_left;
		got = fread(inbuf, 2 * w.channels, chunk, f);
		if (!got)
			break;
		if (w.channels == 1) {
			for (k = 0; k < got; k++)
				outbuf[2 * k] = outbuf[2 * k + 1] = inbuf[k];
		} else {
			memcpy(outbuf, inbuf, got * 4);
		}
		while (off < got && !interrupted) {
			struct snd_xferi xfer;
			memset(&xfer, 0, sizeof(xfer));
			xfer.buf = outbuf + 2 * off;
			xfer.frames = got - off;
			if (ioctl(fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &xfer) < 0) {
				if (errno == EINTR)
					continue;
				if (errno == EPIPE) {
					xruns++;
					if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0)
						return 1;
					continue;
				}
				fprintf(stderr, "wavplay: WRITEI: %s\n",
					strerror(errno));
				return 1;
			}
			if (xfer.result <= 0)
				return 1;
			off += (unsigned int)xfer.result;
		}
		frames_left -= got;
	}
	fclose(f);
	if (interrupted) {
		ioctl(fd, SNDRV_PCM_IOCTL_DROP);
		close(fd);
		printf("stopped\n");
		return 130;
	}
	ioctl(fd, SNDRV_PCM_IOCTL_DRAIN);
	close(fd);
	printf("done, %d xruns\n", xruns);
	if (mixer_rc < 0) {
		fprintf(stderr, "wavplay: WARNING mixer not set, expect silence\n");
		return 3;
	}
	return 0;
}
