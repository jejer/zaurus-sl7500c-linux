/*
 * toneplay - minimal ALSA tone player for Sharp SL-7500C (PXA255 + WM8731)
 *
 * No alsa-lib: talks to /dev/snd/controlC0 and /dev/snd/pcmC0D0p with
 * raw kernel ioctls (<sound/asound.h>), so it can be statically linked
 * against plain glibc and dropped into the BusyBox initramfs (which has
 * no libc / no libasound at all).
 *
 * Why the mixer setup matters on this machine (checked in
 * linux-7.3.1 sound/soc/codecs/wm8731.c + sound/soc/pxa/corgi.c):
 *  - WM8731 register defaults: APANA=0x0a, probe clears BYPASS, leaving
 *    DACSEL (bit4) = 0.  The DAPM control "HiFi Playback Switch" is
 *    therefore OFF by default: DAC is not routed to the output mixer
 *    and playback is silent even though PCM writes succeed.
 *  - "Master Playback Volume" default is 121/127 = 0 dB (LOUT1V=0x79),
 *    i.e. not muted but loud; we set a saner level.
 *  - corgi machine driver defaults: "Jack Function"=Headphone (0),
 *    "Speaker Function"=On (0), so both headphone jack and the
 *    internal speaker amp path are enabled; we set them explicitly
 *    anyway in case something changed them.
 *  - pxa2xx-i2s only supports S16_LE, exactly 2 channels, and rates
 *    8000/11025/16000/22050/44100/48000/96000.  We default to 48000
 *    (12.288 MHz codec clock family, corgi_hw_params()).
 *
 * Usage: toneplay [options]
 *   -d SECONDS   duration (default 3, fractional ok)
 *   -f HZ        tone frequency (default 440)
 *   -v VOL       Master Playback Volume 0..127 (default 110 = -11 dB;
 *                121 = 0 dB, 127 = +6 dB, <=48 is effectively mute)
 *   -a AMP       sample amplitude 0..32767 (default 12000)
 *   -r RATE      sample rate (default 48000)
 *   -L / -R      left channel only / right channel only
 *   --no-mixer   do not touch mixer controls
 *   --list       list all mixer controls with values, then exit
 *   --pcm PATH   PCM device (default /dev/snd/pcmC0D0p)
 *   --ctl PATH   control device (default /dev/snd/controlC0)
 *   --dump PATH  write raw S16_LE stereo to PATH instead of playing
 *                (no device/mixer access; for offline verification)
 *
 * Exit status: 0 = tone played (and required mixer controls set),
 * 1 = PCM/device error, 2 = usage error,
 * 3 = tone written but a required mixer control could not be set
 *     (expect silence), 130 = interrupted.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <math.h>
#include <limits.h>
#include <sys/ioctl.h>
#include <sound/asound.h>

static volatile sig_atomic_t interrupted;
static void on_sigint(int sig) { (void)sig; interrupted = 1; }

/* ---------------- mixer (control device) ---------------- */

struct ctl {
	int fd;
	struct snd_ctl_elem_id *ids;
	unsigned int count;
};

static int ctl_open(struct ctl *c, const char *path)
{
	struct snd_ctl_elem_list list;

	c->fd = open(path, O_RDWR);
	if (c->fd < 0) {
		fprintf(stderr, "toneplay: open %s: %s\n", path, strerror(errno));
		return -1;
	}
	memset(&list, 0, sizeof(list));
	if (ioctl(c->fd, SNDRV_CTL_IOCTL_ELEM_LIST, &list) < 0) {
		fprintf(stderr, "toneplay: ELEM_LIST: %s\n", strerror(errno));
		return -1;
	}
	c->count = list.count;
	c->ids = calloc(c->count ? c->count : 1, sizeof(*c->ids));
	if (!c->ids)
		return -1;
	memset(&list, 0, sizeof(list));
	list.space = c->count;
	list.pids = c->ids;
	if (ioctl(c->fd, SNDRV_CTL_IOCTL_ELEM_LIST, &list) < 0) {
		fprintf(stderr, "toneplay: ELEM_LIST(2): %s\n", strerror(errno));
		return -1;
	}
	c->count = list.used;
	return 0;
}

static const char *type_name(int type)
{
	switch (type) {
	case SNDRV_CTL_ELEM_TYPE_BOOLEAN: return "bool";
	case SNDRV_CTL_ELEM_TYPE_INTEGER: return "int";
	case SNDRV_CTL_ELEM_TYPE_ENUMERATED: return "enum";
	case SNDRV_CTL_ELEM_TYPE_BYTES: return "bytes";
	case SNDRV_CTL_ELEM_TYPE_INTEGER64: return "int64";
	default: return "?";
	}
}

static int ctl_read(struct ctl *c, const struct snd_ctl_elem_id *id,
		    struct snd_ctl_elem_info *info,
		    struct snd_ctl_elem_value *val)
{
	memset(info, 0, sizeof(*info));
	info->id = *id;
	if (ioctl(c->fd, SNDRV_CTL_IOCTL_ELEM_INFO, info) < 0)
		return -1;
	memset(val, 0, sizeof(*val));
	val->id = *id;
	if (ioctl(c->fd, SNDRV_CTL_IOCTL_ELEM_READ, val) < 0)
		return -1;
	return 0;
}

static void print_value(const struct snd_ctl_elem_info *info,
			const struct snd_ctl_elem_value *val)
{
	unsigned int i, n = info->count;

	if (n > 8)
		n = 8;
	for (i = 0; i < n; i++) {
		if (i)
			printf(",");
		if (info->type == SNDRV_CTL_ELEM_TYPE_ENUMERATED)
			printf("%u", val->value.enumerated.item[i]);
		else if (info->type == SNDRV_CTL_ELEM_TYPE_INTEGER64)
			printf("%lld", val->value.integer64.value[i]);
		else
			printf("%ld", val->value.integer.value[i]);
	}
	if (info->type == SNDRV_CTL_ELEM_TYPE_INTEGER ||
	    info->type == SNDRV_CTL_ELEM_TYPE_BOOLEAN)
		printf(" (range %ld..%ld)", info->value.integer.min,
		       info->value.integer.max);
	if (info->type == SNDRV_CTL_ELEM_TYPE_ENUMERATED) {
		/* resolve current item name */
		struct snd_ctl_elem_info ei = *info;
		ei.value.enumerated.item = val->value.enumerated.item[0];
		printf(" (items %u)", info->value.enumerated.items);
		(void)ei;
	}
}

static void ctl_list(struct ctl *c)
{
	unsigned int i;

	printf("mixer controls (%u):\n", c->count);
	for (i = 0; i < c->count; i++) {
		struct snd_ctl_elem_info info;
		struct snd_ctl_elem_value val;

		if (ctl_read(c, &c->ids[i], &info, &val) < 0) {
			printf("  #%u '%s': read failed: %s\n",
			       c->ids[i].numid, c->ids[i].name, strerror(errno));
			continue;
		}
		printf("  #%u iface=%d '%s' %s count=%u value=",
		       c->ids[i].numid, c->ids[i].iface, c->ids[i].name,
		       type_name(info.type), info.count);
		print_value(&info, &val);
		printf("\n");
	}
}

/* Set every value of the named MIXER control to v.  Returns 0 on
 * success, -1 if not found / write failed.  Prints before -> after. */
static int ctl_set(struct ctl *c, const char *name, long v)
{
	unsigned int i;

	for (i = 0; i < c->count; i++) {
		struct snd_ctl_elem_info info;
		struct snd_ctl_elem_value val;
		unsigned int j;

		if (strcmp((const char *)c->ids[i].name, name) != 0)
			continue;
		if (ctl_read(c, &c->ids[i], &info, &val) < 0) {
			fprintf(stderr, "toneplay: read '%s': %s\n",
				name, strerror(errno));
			return -1;
		}
		printf("mixer '%s': ", name);
		print_value(&info, &val);
		printf(" -> ");
		for (j = 0; j < info.count && j < 128; j++) {
			if (info.type == SNDRV_CTL_ELEM_TYPE_ENUMERATED)
				val.value.enumerated.item[j] = (unsigned int)v;
			else if (info.type == SNDRV_CTL_ELEM_TYPE_INTEGER64)
				val.value.integer64.value[j] = v;
			else
				val.value.integer.value[j] = v;
		}
		if (ioctl(c->fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &val) < 0) {
			fprintf(stderr, "\ntoneplay: write '%s': %s\n",
				name, strerror(errno));
			return -1;
		}
		if (ctl_read(c, &c->ids[i], &info, &val) == 0)
			print_value(&info, &val);
		printf("\n");
		fflush(stdout);
		return 0;
	}
	fprintf(stderr, "toneplay: mixer control '%s' not found\n", name);
	return -1;
}

/* Returns 0 if required controls were set, -1 otherwise. */
static int mixer_setup(const char *ctl_path, long volume)
{
	struct ctl c;
	int required_ok = 1;

	memset(&c, 0, sizeof(c));
	if (ctl_open(&c, ctl_path) < 0)
		return -1;
	/* DAC -> output mixer routing: OFF by default, the big one. */
	if (ctl_set(&c, "Output Mixer HiFi Playback Switch", 1) < 0)
		required_ok = 0;
	if (ctl_set(&c, "Master Playback Volume", volume) < 0)
		required_ok = 0;
	/* Defaults are already Headphone/On; set explicitly, non-fatal. */
	ctl_set(&c, "Jack Function", 0);	/* 0 = Headphone */
	ctl_set(&c, "Speaker Function", 0);	/* 0 = On */
	close(c.fd);
	free(c.ids);
	return required_ok ? 0 : -1;
}

/* ---------------- PCM playback ---------------- */

static void hw_set_mask(struct snd_pcm_hw_params *p, int param, int val)
{
	struct snd_mask *m = &p->masks[param - SNDRV_PCM_HW_PARAM_FIRST_MASK];

	memset(m, 0, sizeof(*m));
	m->bits[val >> 5] = 1U << (val & 31);
}

static void hw_set_interval(struct snd_pcm_hw_params *p, int param,
			    unsigned int val)
{
	struct snd_interval *iv =
		&p->intervals[param - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];

	iv->min = iv->max = val;
	iv->openmin = iv->openmax = iv->empty = 0;
	iv->integer = 1;
}

static unsigned int hw_get_interval(const struct snd_pcm_hw_params *p,
				    int param)
{
	return p->intervals[param - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].min;
}

#define TABLE_BITS 11
#define TABLE_SIZE (1 << TABLE_BITS)
static int16_t sine_table[TABLE_SIZE];

static void init_sine(void)
{
	int i;

	for (i = 0; i < TABLE_SIZE; i++)
		sine_table[i] = (int16_t)lrint(
			sin(2.0 * M_PI * i / TABLE_SIZE) * 32767.0);
}

/* Generate one chunk; returns frames generated. */
static unsigned int gen_chunk(int16_t *buf, unsigned int frames,
			      uint32_t *phase, uint32_t phase_inc,
			      long amp, int chan_mode,
			      unsigned long long done,
			      unsigned long long total,
			      unsigned int fade_frames)
{
	unsigned int i;

	for (i = 0; i < frames; i++) {
		unsigned long long pos = done + i;
		long scale = amp;
		int32_t s;

		if (pos < fade_frames)
			scale = amp * (long)pos / (long)fade_frames;
		else if (total - pos < fade_frames)
			scale = amp * (long)(total - pos) / (long)fade_frames;
		s = (int32_t)sine_table[*phase >> (32 - TABLE_BITS)] *
		    scale / 32767;
		*phase += phase_inc;
		buf[2 * i]     = (chan_mode == 2) ? 0 : (int16_t)s;
		buf[2 * i + 1] = (chan_mode == 1) ? 0 : (int16_t)s;
	}
	return frames;
}

struct opts {
	double seconds;
	long freq;
	long volume;
	long amp;
	unsigned int rate;
	int chan_mode;		/* 0 both, 1 left only, 2 right only */
	int no_mixer;
	int list;
	const char *pcm_path;
	const char *ctl_path;
	const char *dump_path;
};

static int play(const struct opts *o)
{
	int fd = -1;
	FILE *dump = NULL;
	struct snd_pcm_hw_params hw;
	struct snd_pcm_sw_params sw;
	unsigned int period = 1024, periods = 4;
	unsigned long long total, done = 0;
	uint32_t phase = 0, phase_inc;
	unsigned int fade;
	int16_t buf[1024 * 2];
	int xruns = 0;

	total = (unsigned long long)(o->seconds * o->rate + 0.5);
	phase_inc = (uint32_t)(((unsigned long long)o->freq << 32) / o->rate);
	fade = o->rate / 100;	/* 10 ms fade in/out, avoids clicks */
	if (fade > total / 2)
		fade = (unsigned int)(total / 2);
	if (fade == 0)
		fade = 1;

	if (o->dump_path) {
		dump = fopen(o->dump_path, "wb");
		if (!dump) {
			fprintf(stderr, "toneplay: open %s: %s\n",
				o->dump_path, strerror(errno));
			return 1;
		}
	} else {
		fd = open(o->pcm_path, O_WRONLY);
		if (fd < 0) {
			fprintf(stderr, "toneplay: open %s: %s\n",
				o->pcm_path, strerror(errno));
			if (errno == ENOENT)
				fprintf(stderr, "  (no such device: card not "
					"registered? check /proc/asound/cards "
					"and ls /dev/snd)\n");
			if (errno == EBUSY)
				fprintf(stderr, "  (device busy: another "
					"process has the PCM open)\n");
			return 1;
		}

		memset(&hw, 0, sizeof(hw));
		{
			unsigned int i;
			for (i = 0; i < sizeof(hw.masks) / sizeof(hw.masks[0]); i++)
				memset(&hw.masks[i], 0xff, sizeof(hw.masks[i]));
			for (i = 0; i < sizeof(hw.intervals) /
					sizeof(hw.intervals[0]); i++) {
				hw.intervals[i].min = 0;
				hw.intervals[i].max = UINT_MAX;
			}
		}
		hw.rmask = ~0U;
		hw_set_mask(&hw, SNDRV_PCM_HW_PARAM_ACCESS,
			    SNDRV_PCM_ACCESS_RW_INTERLEAVED);
		hw_set_mask(&hw, SNDRV_PCM_HW_PARAM_FORMAT,
			    SNDRV_PCM_FORMAT_S16_LE);
		hw_set_mask(&hw, SNDRV_PCM_HW_PARAM_SUBFORMAT,
			    SNDRV_PCM_SUBFORMAT_STD);
		hw_set_interval(&hw, SNDRV_PCM_HW_PARAM_CHANNELS, 2);
		hw_set_interval(&hw, SNDRV_PCM_HW_PARAM_RATE, o->rate);
		hw_set_interval(&hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, period);
		hw_set_interval(&hw, SNDRV_PCM_HW_PARAM_PERIODS, periods);
		hw_set_interval(&hw, SNDRV_PCM_HW_PARAM_BUFFER_SIZE,
				period * periods);

		if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hw) < 0) {
			fprintf(stderr, "toneplay: HW_PARAMS "
				"(S16_LE/2ch/%uHz/period %u x %u): %s\n",
				o->rate, period, periods, strerror(errno));
			fprintf(stderr, "  pxa2xx-i2s supports only S16_LE, "
				"2ch, rates 8000/11025/16000/22050/44100/"
				"48000/96000\n");
			close(fd);
			return 1;
		}
		printf("pcm: rate=%u channels=%u period=%u buffer=%u frames\n",
		       hw_get_interval(&hw, SNDRV_PCM_HW_PARAM_RATE),
		       hw_get_interval(&hw, SNDRV_PCM_HW_PARAM_CHANNELS),
		       hw_get_interval(&hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE),
		       hw_get_interval(&hw, SNDRV_PCM_HW_PARAM_BUFFER_SIZE));
		period = hw_get_interval(&hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE);
		if (period == 0 || period > 1024)
			period = 1024;

		memset(&sw, 0, sizeof(sw));
		sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
		sw.period_step = 1;
		sw.avail_min = period;
		sw.xfer_align = 1;
		sw.start_threshold = period;
		sw.stop_threshold = period * periods;
		sw.silence_threshold = 0;
		sw.silence_size = 0;
		sw.proto = SNDRV_PCM_VERSION;
		if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0) {
			fprintf(stderr, "toneplay: SW_PARAMS: %s\n",
				strerror(errno));
			close(fd);
			return 1;
		}
		if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0) {
			fprintf(stderr, "toneplay: PREPARE: %s\n",
				strerror(errno));
			close(fd);
			return 1;
		}
	}

	printf("%s %ld Hz, %.2f s, %u Hz S16_LE stereo, amp %ld%s\n",
	       dump ? "dumping" : "playing", o->freq, o->seconds,
	       o->rate, o->amp,
	       o->chan_mode == 1 ? ", left only" :
	       o->chan_mode == 2 ? ", right only" : "");
	fflush(stdout);

	while (done < total && !interrupted) {
		unsigned int chunk = period;
		unsigned int off = 0;

		if (chunk > total - done)
			chunk = (unsigned int)(total - done);
		gen_chunk(buf, chunk, &phase, phase_inc, o->amp,
			  o->chan_mode, done, total, fade);

		if (dump) {
			if (fwrite(buf, 4, chunk, dump) != chunk) {
				fprintf(stderr, "toneplay: write dump: %s\n",
					strerror(errno));
				fclose(dump);
				return 1;
			}
			done += chunk;
			continue;
		}

		while (off < chunk && !interrupted) {
			struct snd_xferi xfer;

			memset(&xfer, 0, sizeof(xfer));
			xfer.buf = buf + 2 * off;
			xfer.frames = chunk - off;
			if (ioctl(fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &xfer) < 0) {
				if (errno == EINTR)
					continue;
				if (errno == EPIPE) {
					/* underrun (xrun): re-prepare, retry */
					xruns++;
					fprintf(stderr, "toneplay: xrun #%d, "
						"re-preparing\n", xruns);
					if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0) {
						fprintf(stderr, "toneplay: "
							"PREPARE after xrun: %s\n",
							strerror(errno));
						close(fd);
						return 1;
					}
					continue;
				}
				fprintf(stderr, "toneplay: WRITEI_FRAMES at "
					"frame %llu/%llu: %s\n",
					done + off, total, strerror(errno));
				close(fd);
				return 1;
			}
			if (xfer.result <= 0) {
				fprintf(stderr, "toneplay: WRITEI_FRAMES "
					"returned %ld frames\n",
					(long)xfer.result);
				close(fd);
				return 1;
			}
			off += (unsigned int)xfer.result;
		}
		done += chunk;
	}

	if (dump) {
		fclose(dump);
		printf("wrote %llu frames (%llu bytes) to %s\n",
		       done, done * 4, o->dump_path);
		return 0;
	}

	if (interrupted) {
		ioctl(fd, SNDRV_PCM_IOCTL_DROP);
		close(fd);
		printf("interrupted after %llu/%llu frames\n", done, total);
		return 130;
	}
	/* Wait until the last samples have actually left the DAC. */
	if (ioctl(fd, SNDRV_PCM_IOCTL_DRAIN) < 0)
		fprintf(stderr, "toneplay: DRAIN: %s (tone may be cut short)\n",
			strerror(errno));
	close(fd);
	printf("done: %llu frames written, %d xruns. "
	       "If silent, run: toneplay --list\n", done, xruns);
	return 0;
}

static void usage(FILE *f)
{
	fprintf(f,
"usage: toneplay [-d seconds] [-f hz] [-v volume0-127] [-a amp]\n"
"                [-r rate] [-L|-R] [--no-mixer] [--list]\n"
"                [--pcm path] [--ctl path] [--dump rawfile]\n"
"defaults: -d 3 -f 440 -v 110 -a 12000 -r 48000\n"
"          --pcm /dev/snd/pcmC0D0p --ctl /dev/snd/controlC0\n");
}

int main(int argc, char **argv)
{
	struct opts o;
	struct sigaction sa;
	int i, rc, mixer_rc = 0;

	memset(&o, 0, sizeof(o));
	o.seconds = 3.0;
	o.freq = 440;
	o.volume = 110;
	o.amp = 12000;
	o.rate = 48000;
	o.pcm_path = "/dev/snd/pcmC0D0p";
	o.ctl_path = "/dev/snd/controlC0";

	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		const char *next = (i + 1 < argc) ? argv[i + 1] : NULL;

		if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
			usage(stdout);
			return 0;
		} else if (!strcmp(a, "-d") && next) {
			o.seconds = strtod(next, NULL); i++;
		} else if (!strcmp(a, "-f") && next) {
			o.freq = strtol(next, NULL, 0); i++;
		} else if (!strcmp(a, "-v") && next) {
			o.volume = strtol(next, NULL, 0); i++;
		} else if (!strcmp(a, "-a") && next) {
			o.amp = strtol(next, NULL, 0); i++;
		} else if (!strcmp(a, "-r") && next) {
			o.rate = (unsigned int)strtoul(next, NULL, 0); i++;
		} else if (!strcmp(a, "-L")) {
			o.chan_mode = 1;
		} else if (!strcmp(a, "-R")) {
			o.chan_mode = 2;
		} else if (!strcmp(a, "--no-mixer")) {
			o.no_mixer = 1;
		} else if (!strcmp(a, "--list")) {
			o.list = 1;
		} else if (!strcmp(a, "--pcm") && next) {
			o.pcm_path = next; i++;
		} else if (!strcmp(a, "--ctl") && next) {
			o.ctl_path = next; i++;
		} else if (!strcmp(a, "--dump") && next) {
			o.dump_path = next; i++;
		} else {
			fprintf(stderr, "toneplay: unknown/incomplete option '%s'\n", a);
			usage(stderr);
			return 2;
		}
	}
	if (o.seconds <= 0 || o.seconds > 3600 || o.freq <= 0 ||
	    o.freq >= (long)o.rate / 2 || o.volume < 0 || o.volume > 127 ||
	    o.amp < 0 || o.amp > 32767 || o.rate < 8000) {
		fprintf(stderr, "toneplay: parameter out of range\n");
		usage(stderr);
		return 2;
	}

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_sigint;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0;	/* no SA_RESTART: blocking write must break */
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	init_sine();

	if (o.list) {
		struct ctl c;

		memset(&c, 0, sizeof(c));
		if (ctl_open(&c, o.ctl_path) < 0)
			return 1;
		ctl_list(&c);
		close(c.fd);
		free(c.ids);
		return 0;
	}

	if (!o.no_mixer && !o.dump_path)
		mixer_rc = mixer_setup(o.ctl_path, o.volume);

	rc = play(&o);
	if (rc == 0 && mixer_rc < 0) {
		fprintf(stderr, "toneplay: WARNING required mixer control "
			"not set; DAC routing may be off (expect silence)\n");
		return 3;
	}
	return rc;
}
