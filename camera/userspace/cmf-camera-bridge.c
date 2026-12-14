// SPDX-License-Identifier: GPL-2.0
/*
 * CMF Phone 1 Am79: on-demand PipeWire camera node backed by the camera
 * broker's YUV lease.
 *
 * The node is always visible. The broker lease is taken only while at least
 * one consumer is streaming, and returned GRACE_MS after the last one stops.
 * Frames come from /dev/video0 (cmf-yuv, NV21 1440x1082, stride 1472) by
 * mmap and are repacked to stride 1440 into PipeWire SHM buffers.
 *
 * Stage 105 F2: when the broker ends a lease because the session locked or
 * is suspending, the capture thread keeps asking for a new lease (3 s, then
 * backing off to 10 s, for up to 10 minutes) while a consumer still streams,
 * so the picture comes back after unlock without the app reopening the camera.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <linux/videodev2.h>

#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <spa/param/buffers.h>
#include <spa/buffer/meta.h>
#include "nv21-rotate.h"

#define BROKER_SOCK	"/run/cmf-camera/control.sock"
#define VIDEO_DEV	"/dev/video0"
#define SRC_WIDTH	1440
#define SRC_HEIGHT	1082
#define SRC_STRIDE	1472
#define SRC_SIZE	(SRC_STRIDE * (SRC_HEIGHT + SRC_HEIGHT / 2))
#define TOP_CROP	2 /* two sensor rows make the portrait width 1080 */
#define OUT_WIDTH	(SRC_HEIGHT - TOP_CROP)
#define OUT_HEIGHT	SRC_WIDTH
#define OUT_STRIDE	((OUT_WIDTH + 3) & ~3)
#define OUT_SIZE	(OUT_STRIDE * (OUT_HEIGHT + OUT_HEIGHT / 2))
#define NBUF		4
#define READY_MS	15000
#define GRACE_MS	2000
#define VIDEO_WAIT_MS	3000
#define RESUME_MIN_MS	3000
#define RESUME_MAX_MS	10000
#define RESUME_GIVEUP_MS	600000	/* stop retrying after 10 min refused */

#define LOG(fmt, ...) do { fprintf(stderr, "cmf-bridge: " fmt "\n", ##__VA_ARGS__); } while (0)

struct vbuf { void *ptr; size_t len; };

static struct {
	struct pw_thread_loop *loop;
	struct pw_stream *stream;
	struct spa_source *grace;
	bool want;			/* consumer streaming (written by the loop thread) */

	pthread_t thread;
	bool thread_live;		/* loop thread only */
	int stop_fd;			/* eventfd: ask capture thread to stop */

	/* Frame handoff from capture thread to process callback. */
	pthread_mutex_t lock;
	int video_fd;
	struct vbuf v[NBUF];
	int pending;			/* v4l2 index awaiting copy, or -1 */
	uint64_t pending_ts, pending_seq;
	uint64_t frames, copied, dropped, lease_count;
	double copy_ns;
} g = { .pending = -1, .video_fd = -1, .stop_fd = -1,
	.lock = PTHREAD_MUTEX_INITIALIZER };

static uint64_t now_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec;
}

static bool wanted(void)
{
	return __atomic_load_n(&g.want, __ATOMIC_ACQUIRE);
}

static void set_want(bool v)
{
	__atomic_store_n(&g.want, v, __ATOMIC_RELEASE);
}

static int xioctl(int fd, unsigned long req, void *arg)
{
	int r;
	do r = ioctl(fd, req, arg); while (r < 0 && errno == EINTR);
	return r;
}

/* Read one line from the broker, waiting up to ms or until stop_fd fires. */
static int broker_line(int fd, char *buf, size_t cap, int ms)
{
	size_t n = 0;
	uint64_t end = now_ns() + (uint64_t)ms * 1000000ull;

	while (n + 1 < cap) {
		struct pollfd p[2] = { { fd, POLLIN, 0 }, { g.stop_fd, POLLIN, 0 } };
		int64_t left = (int64_t)(end - now_ns()) / 1000000;
		if (left <= 0)
			return -ETIMEDOUT;
		if (poll(p, 2, (int)left) < 0) {
			if (errno == EINTR) continue;
			return -errno;
		}
		if (p[1].revents)
			return -ECANCELED;
		if (!p[0].revents)
			continue;
		ssize_t r = read(fd, buf + n, 1);
		if (r <= 0)
			return r ? -errno : -EPIPE;
		if (buf[n++] == '\n')
			break;
	}
	buf[n] = 0;
	return (int)n;
}

/* The broker answers busy while it finishes the previous lease's cleanup and
 * postflight, which outlasts /dev/video0. Retry busy for BUSY_MS. */
#define BUSY_MS		10000
static int broker_acquire_once(void);

static int broker_acquire(void)
{
	uint64_t end = now_ns() + BUSY_MS * 1000000ull;
	int r, tries = 0;

	while ((r = broker_acquire_once()) == -EAGAIN && now_ns() < end) {
		struct pollfd p = { g.stop_fd, POLLIN, 0 };
		tries++;
		if (poll(&p, 1, 500) > 0)
			return -ECANCELED;
	}
	if (tries)
		LOG("broker busy retries: %d", tries);
	return r == -EAGAIN ? -EBUSY : r;
}

static int broker_acquire_once(void)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	char line[256];
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0), r;

	if (fd < 0)
		return -errno;
	strcpy(a.sun_path, BROKER_SOCK);
	if (connect(fd, (void *)&a, sizeof(a)) < 0 ||
	    write(fd, "ACQUIRE YUV\n", 12) != 12) {
		r = -errno;
		LOG("broker connect failed: %s", strerror(-r));
		close(fd);
		return r;
	}
	r = broker_line(fd, line, sizeof(line), READY_MS);
	if (r < 0) {
		LOG("broker no reply: %s", strerror(-r));
		close(fd);
		return r;
	}
	if (strcmp(line, "READY\n")) {
		bool busy = !strcmp(line, "ERROR Camera is busy\n");
		/* A lock or suspend during lease setup: resumable like RELEASE LOCK. */
		bool paused = !strcmp(line, "ERROR Camera paused because the session changed.\n");
		line[strcspn(line, "\n")] = 0;
		if (!busy)
			LOG("broker refused: %s", line);
		close(fd);
		return busy ? -EAGAIN : paused ? -EINTR : -EPERM;
	}
	return fd;
}

static int video_open(void)
{
	uint64_t end = now_ns() + VIDEO_WAIT_MS * 1000000ull;
	int fd;

	/* The node is registered before READY, but allow udev a moment. */
	while ((fd = open(VIDEO_DEV, O_RDWR | O_CLOEXEC)) < 0) {
		if (now_ns() > end)
			return -errno;
		usleep(50000);
	}
	struct v4l2_capability cap = { 0 };
	struct v4l2_format f = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
	if (xioctl(fd, VIDIOC_QUERYCAP, &cap) || strcmp((char *)cap.driver, "cmf-yuv") ||
	    xioctl(fd, VIDIOC_G_FMT, &f) || f.fmt.pix.pixelformat != V4L2_PIX_FMT_NV21 ||
	    f.fmt.pix.width != SRC_WIDTH || f.fmt.pix.height != SRC_HEIGHT ||
	    f.fmt.pix.bytesperline != SRC_STRIDE || f.fmt.pix.sizeimage != SRC_SIZE) {
		LOG("unexpected video node (driver %s, %ux%u bpl %u size %u)", cap.driver,
		    f.fmt.pix.width, f.fmt.pix.height, f.fmt.pix.bytesperline, f.fmt.pix.sizeimage);
		close(fd);
		return -ENODEV;
	}
	/* Automatic exposure (V4L2_EXPOSURE_AUTO = 0). Not fatal if refused. */
	struct v4l2_control c = { .id = V4L2_CID_EXPOSURE_AUTO, .value = V4L2_EXPOSURE_AUTO };
	if (xioctl(fd, VIDIOC_S_CTRL, &c))
		LOG("auto exposure not set: %s", strerror(errno));
	return fd;
}

static int video_start(int fd)
{
	struct v4l2_requestbuffers rb = { .count = NBUF, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
					  .memory = V4L2_MEMORY_MMAP };
	if (xioctl(fd, VIDIOC_REQBUFS, &rb) || rb.count < 2)
		return -errno ?: -ENOMEM;
	for (unsigned i = 0; i < rb.count && i < NBUF; i++) {
		struct v4l2_buffer b = { .index = i, .type = rb.type, .memory = rb.memory };
		if (xioctl(fd, VIDIOC_QUERYBUF, &b))
			return -errno;
		g.v[i].len = b.length;
		g.v[i].ptr = mmap(NULL, b.length, PROT_READ, MAP_SHARED, fd, b.m.offset);
		if (g.v[i].ptr == MAP_FAILED) {
			g.v[i].ptr = NULL;
			return -errno;
		}
		if (xioctl(fd, VIDIOC_QBUF, &b))
			return -errno;
	}
	int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	return xioctl(fd, VIDIOC_STREAMON, &type) ? -errno : 0;
}

static void video_requeue(int idx)
{
	struct v4l2_buffer b = { .index = idx, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
				 .memory = V4L2_MEMORY_MMAP };
	if (g.video_fd >= 0 && xioctl(g.video_fd, VIDIOC_QBUF, &b))
		LOG("QBUF %d: %s", idx, strerror(errno));
}

static void video_close(int fd)
{
	int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

	pthread_mutex_lock(&g.lock);
	g.pending = -1;
	g.video_fd = -1;
	xioctl(fd, VIDIOC_STREAMOFF, &type);
	for (int i = 0; i < NBUF; i++) {
		if (g.v[i].ptr)
			munmap(g.v[i].ptr, g.v[i].len);
		g.v[i].ptr = NULL;
	}
	pthread_mutex_unlock(&g.lock);
	struct v4l2_requestbuffers rb = { .count = 0, .type = type, .memory = V4L2_MEMORY_MMAP };
	xioctl(fd, VIDIOC_REQBUFS, &rb);
	close(fd);
}

/* Runs in the loop thread. The capture thread never takes the loop lock,
 * so the loop thread may join it directly. */
static int do_trigger(struct spa_loop *loop, bool async, uint32_t seq, const void *data,
		      size_t size, void *user_data)
{
	(void)loop; (void)async; (void)seq; (void)data; (void)size; (void)user_data;
	if (wanted())
		pw_stream_trigger_process(g.stream);
	return 0;
}

enum lease_end {
	LEASE_DONE,	/* stop: the consumer left, an error, or a final refusal */
	LEASE_PAUSED,	/* the broker ended a granted lease for a lock or suspend */
	LEASE_REFUSED,	/* refused while resuming (still locked); try again later */
};

static bool pause_reason(const char *line)
{
	return !strncmp(line, "RELEASE LOCK", 12) || !strncmp(line, "RELEASE SUSPEND", 15);
}

/* After a stream error, give the broker a moment to say why the lease ended. */
static enum lease_end lease_reason(int bfd, int ms)
{
	char line[256] = "";
	struct pollfd p = { bfd, POLLIN, 0 };
	ssize_t n;

	if (poll(&p, 1, ms) <= 0)
		return LEASE_DONE;
	n = read(bfd, line, sizeof(line) - 1);
	line[n > 0 ? n : 0] = 0;
	line[strcspn(line, "\n")] = 0;
	LOG("broker ended lease: %s", n > 0 ? line : "socket closed");
	return pause_reason(line) ? LEASE_PAUSED : LEASE_DONE;
}

static enum lease_end capture_lease(bool resuming)
{
	uint64_t t0 = now_ns(), start_frames = g.frames, start_drops = g.dropped;
	int bfd = broker_acquire(), vfd = -1, r;
	enum lease_end end = LEASE_DONE;

	if (bfd == -EINTR)
		return LEASE_PAUSED;
	if (bfd < 0)
		return resuming && bfd != -ECANCELED ? LEASE_REFUSED : LEASE_DONE;
	g.lease_count++;
	LOG("lease %llu READY after %.2f s", (unsigned long long)g.lease_count,
	    (now_ns() - t0) / 1e9);
	vfd = video_open();
	if (vfd < 0) {
		LOG("video open failed: %s", strerror(-vfd));
		goto out;
	}
	pthread_mutex_lock(&g.lock);
	g.video_fd = vfd;
	pthread_mutex_unlock(&g.lock);
	r = video_start(vfd);
	if (r) {
		LOG("stream start failed: %s", strerror(-r));
		goto out;
	}
	t0 = now_ns();
	for (;;) {
		struct pollfd p[3] = { { vfd, POLLIN, 0 }, { bfd, POLLIN, 0 }, { g.stop_fd, POLLIN, 0 } };
		if (poll(p, 3, 2000) < 0) {
			if (errno == EINTR) continue;
			break;
		}
		if (p[2].revents)
			break;
		if (p[1].revents) {
			char line[256] = "";
			ssize_t n = read(bfd, line, sizeof(line) - 1);
			line[n > 0 ? n : 0] = 0;
			line[strcspn(line, "\n")] = 0;
			LOG("broker ended lease: %s", n > 0 ? line : "socket closed");
			if (pause_reason(line))
				end = LEASE_PAUSED;
			break;
		}
		if (!p[0].revents) {
			LOG("no frame for 2 s");
			continue;
		}
		struct v4l2_buffer b = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
		if (xioctl(vfd, VIDIOC_DQBUF, &b)) {
			if (errno == EAGAIN) continue;
			LOG("DQBUF: %s", strerror(errno));
			end = lease_reason(bfd, 2000);
			break;
		}
		int old;
		pthread_mutex_lock(&g.lock);
		old = g.pending;
		g.pending = b.index;
		g.pending_ts = (uint64_t)b.timestamp.tv_sec * 1000000000ull + b.timestamp.tv_usec * 1000ull;
		g.pending_seq = b.sequence;
		g.frames++;
		if (old >= 0) {
			if (wanted())
				g.dropped++;
			video_requeue(old);
		}
		pthread_mutex_unlock(&g.lock);
		pw_loop_invoke(pw_thread_loop_get_loop(g.loop), do_trigger, 0, NULL, 0, false, NULL);
	}
	{
		double s = (now_ns() - t0) / 1e9;
		uint64_t n = g.frames - start_frames;
		LOG("lease %llu stop: frames=%llu dropped=%llu %.3f fps, copy %.2f ms avg",
		    (unsigned long long)g.lease_count, (unsigned long long)n,
		    (unsigned long long)(g.dropped - start_drops), s > 0 ? n / s : 0,
		    g.copied ? g.copy_ns / g.copied / 1e6 : 0);
	}
out:
	if (vfd >= 0)
		video_close(vfd);
	close(bfd);	/* returns the lease */
	LOG("lease %llu returned", (unsigned long long)g.lease_count);
	return end;
}

static void *capture_main(void *arg)
{
	unsigned int wait_ms = RESUME_MIN_MS, tries = 0;
	uint64_t paused_at = 0;
	bool resuming = false;
	enum lease_end end;

	(void)arg;
	while ((end = capture_lease(resuming)) != LEASE_DONE && wanted()) {
		struct pollfd p = { g.stop_fd, POLLIN, 0 };

		if (end == LEASE_PAUSED) {
			LOG("camera paused by the session; retrying while a consumer streams");
			wait_ms = RESUME_MIN_MS;
			tries = 0;
			paused_at = now_ns();
		} else if (now_ns() - paused_at > RESUME_GIVEUP_MS * 1000000ull) {
			LOG("resume refused for %d s, giving up until the stream restarts",
			    RESUME_GIVEUP_MS / 1000);
			break;
		} else if (++tries == 1 || tries % 10 == 0) {
			LOG("resume refused (%u tries), next in %u ms", tries, wait_ms);
		}
		resuming = true;
		if (poll(&p, 1, wait_ms) != 0 || !wanted())
			break;
		if (end == LEASE_REFUSED && wait_ms < RESUME_MAX_MS)
			wait_ms = wait_ms * 2 > RESUME_MAX_MS ? RESUME_MAX_MS : wait_ms * 2;
	}
	if (resuming)
		LOG("resume loop ended (%s)", wanted() ? "lease ended" : "no consumer");
	return NULL;
}

/* Loop thread: called with the thread-loop lock held. */
static void capture_stop(void)
{
	if (!g.thread_live)
		return;
	uint64_t one = 1;
	if (write(g.stop_fd, &one, 8) != 8)
		LOG("stop signal failed");
	pthread_join(g.thread, NULL);
	uint64_t v;
	if (read(g.stop_fd, &v, 8) < 0)
		LOG("stop reset failed");
	g.thread_live = false;
}

static void capture_start(void)
{
	if (g.thread_live) {
		/* A finished thread (refused or ended lease) is reaped here. */
		if (pthread_tryjoin_np(g.thread, NULL))
			return;	/* still holding the lease */
		g.thread_live = false;
	}
	if (pthread_create(&g.thread, NULL, capture_main, NULL) == 0)
		g.thread_live = true;
}

static void on_grace(void *data, uint64_t expirations)
{
	(void)data; (void)expirations;
	if (!wanted()) {
		LOG("no consumers for %d ms, returning camera", GRACE_MS);
		capture_stop();
	}
}

static void on_state(void *data, enum pw_stream_state old, enum pw_stream_state state,
		     const char *error)
{
	(void)data; (void)old;
	LOG("stream %s%s%s", pw_stream_state_as_string(state), error ? ": " : "", error ?: "");
	struct timespec off = { 0 }, never = { 0 };
	if (state == PW_STREAM_STATE_STREAMING) {
		set_want(true);
		pw_loop_update_timer(pw_thread_loop_get_loop(g.loop), g.grace, &never, NULL, false);
		capture_start();
	} else if (wanted()) {
		set_want(false);
		off.tv_sec = GRACE_MS / 1000;
		off.tv_nsec = (GRACE_MS % 1000) * 1000000L;
		pw_loop_update_timer(pw_thread_loop_get_loop(g.loop), g.grace, &off, NULL, false);
	}
}

static void on_process(void *data)
{
	(void)data;
	int idx;
	uint64_t ts, seq;

	pthread_mutex_lock(&g.lock);
	idx = g.pending;
	ts = g.pending_ts;
	seq = g.pending_seq;
	g.pending = -1;
	if (idx < 0 || g.video_fd < 0) {
		pthread_mutex_unlock(&g.lock);
		return;
	}

	struct pw_buffer *pb = pw_stream_dequeue_buffer(g.stream);
	if (!pb) {
		g.dropped++;
		video_requeue(idx);
		pthread_mutex_unlock(&g.lock);
		return;
	}
	struct spa_buffer *sb = pb->buffer;
	struct spa_data *d = &sb->datas[0];
	if (d->data && d->maxsize >= OUT_SIZE && g.v[idx].ptr) {
		uint64_t t = now_ns();
		const uint8_t *src = g.v[idx].ptr;
		uint8_t *dst = d->data;
		memset(dst, 0, OUT_SIZE);
		rotate_nv21_ccw(src + TOP_CROP * SRC_STRIDE, dst,
			       SRC_WIDTH, OUT_WIDTH, SRC_STRIDE, OUT_STRIDE);
		g.copy_ns += now_ns() - t;
		g.copied++;
		d->chunk->offset = 0;
		d->chunk->stride = OUT_STRIDE;
		d->chunk->size = OUT_SIZE;
		d->chunk->flags = 0;
	} else {
		d->chunk->size = 0;
		d->chunk->flags = SPA_CHUNK_FLAG_CORRUPTED;
	}
	struct spa_meta_header *h = spa_buffer_find_meta_data(sb, SPA_META_Header, sizeof(*h));
	if (h) {
		h->pts = ts;
		h->flags = 0;
		h->seq = seq;
		h->dts_offset = 0;
	}
	video_requeue(idx);
	pthread_mutex_unlock(&g.lock);
	pw_stream_queue_buffer(g.stream, pb);
}

static void on_param_changed(void *data, uint32_t id, const struct spa_pod *param)
{
	(void)data;
	if (id != SPA_PARAM_Format || !param)
		return;
	uint8_t buf[1024];
	struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof(buf));
	const struct spa_pod *params[2];
	params[0] = spa_pod_builder_add_object(&b,
		SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
		SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 8),
		SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
		SPA_PARAM_BUFFERS_size, SPA_POD_Int(OUT_SIZE),
		SPA_PARAM_BUFFERS_stride, SPA_POD_Int(OUT_STRIDE),
		SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_MemFd) |
								    (1 << SPA_DATA_MemPtr)));
	params[1] = spa_pod_builder_add_object(&b,
		SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
		SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
		SPA_PARAM_META_size, SPA_POD_Int(sizeof(struct spa_meta_header)));
	pw_stream_update_params(g.stream, params, 2);
}

static const struct pw_stream_events events = {
	PW_VERSION_STREAM_EVENTS,
	.state_changed = on_state,
	.param_changed = on_param_changed,
	.process = on_process,
};

static void on_signal(void *data, int sig)
{
	(void)data;
	LOG("signal %d, exiting", sig);
	pw_thread_loop_signal(g.loop, false);
}

int main(int argc, char **argv)
{
	pw_init(&argc, &argv);
	g.stop_fd = eventfd(0, EFD_CLOEXEC);
	g.loop = pw_thread_loop_new("cmf-camera-bridge", NULL);
	if (!g.loop || g.stop_fd < 0)
		return 1;
	struct pw_loop *l = pw_thread_loop_get_loop(g.loop);

	pw_thread_loop_lock(g.loop);
	pw_loop_add_signal(l, SIGINT, on_signal, NULL);
	pw_loop_add_signal(l, SIGTERM, on_signal, NULL);
	g.grace = pw_loop_add_timer(l, on_grace, NULL);

	g.stream = pw_stream_new_simple(l, "cmf-camera-bridge",
		pw_properties_new(
			PW_KEY_MEDIA_TYPE, "Video",
			PW_KEY_MEDIA_CATEGORY, "Capture",
			PW_KEY_MEDIA_CLASS, "Video/Source",
			PW_KEY_MEDIA_ROLE, "Camera",
			PW_KEY_NODE_NAME, "cmf-front",
			PW_KEY_NODE_DESCRIPTION, "CMF front camera",
			PW_KEY_NODE_NICK, "CMF front camera",
			"api.libcamera.location", "front",
			"device.api", "cmf-broker",
			PW_KEY_PRIORITY_SESSION, "1000",
			NULL),
		&events, NULL);
	if (!g.stream)
		return 1;

	uint8_t buf[1024];
	struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof(buf));
	const struct spa_pod *params[1];
	params[0] = spa_pod_builder_add_object(&b,
		SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
		SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
		SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
		SPA_FORMAT_VIDEO_format, SPA_POD_Id(SPA_VIDEO_FORMAT_NV21),
		SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&SPA_RECTANGLE(OUT_WIDTH, OUT_HEIGHT)),
		SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&SPA_FRACTION(30, 1)));
	if (pw_stream_connect(g.stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
			      PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS,
			      params, 1) < 0) {
		LOG("stream connect failed");
		return 1;
	}
	pw_thread_loop_start(g.loop);
	LOG("node cmf-front published; camera idle until a client streams");
	pw_thread_loop_wait(g.loop);	/* until a signal */
	capture_stop();
	pw_stream_destroy(g.stream);
	pw_thread_loop_unlock(g.loop);
	pw_thread_loop_stop(g.loop);
	pw_thread_loop_destroy(g.loop);
	pw_deinit();
	return 0;
}
