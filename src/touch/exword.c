#include <gint/config.h>

#if GINT_HW_EX

#include <gint/drivers/touch.h>
#include <gint/display.h>
#include <gint/keyboard.h>
#include <gint/cpu.h>
#include <gint/drivers.h>
#include <stdint.h>
#include <gint/rtc.h>
#include "exword_filter.h"

#define IIC_DATA  (*(volatile uint8_t *)0xa4470000)
#define IIC_CTRL  (*(volatile uint8_t *)0xa4470004)
#define IIC_STAT  (*(volatile uint8_t *)0xa4470008)
#define IIC_INT   (*(volatile uint8_t *)0xa447000c)
#define IIC_LOW   (*(volatile uint8_t *)0xa4470010)
#define IIC_HIGH  (*(volatile uint8_t *)0xa4470014)
#define PEN_PORT  (*(volatile uint8_t *)0xa4050134)
#define PEN_CTRL  (*(volatile uint16_t *)0xa4050114)
#define FRQCR     (*(volatile uint32_t *)0xa4150000)
#define OS_TOUCH_CALIB ((volatile int32_t *)0xac000054)

#define IIC_LIMIT 100000

/* ROM32A LCD_ValidateSubDisplayWindow() fallback calibration. */
#define EX_X_OFFSET 0x7e
#define EX_Y_OFFSET 0xe9
#define EX_X_SCALE  0x689
#define EX_Y_SCALE  0xb17
#define EX_X_TARGET 0x1fd
#define EX_Y_TARGET 0x12f

static struct exword_touch_debug debug_scan;
static int touch_ready;
static int fast_touch;
static int stabilize_level;
static struct exword_touch_filter touch_filter;
static uint16_t saved_pen_ctrl;
static uint8_t saved_iic_ctrl, saved_iic_int, saved_iic_low, saved_iic_high;
static int iic_budget;
static int calibration_ready;
static struct exword_touch_calibration calibration = {
	.x_offset = EX_X_OFFSET,
	.y_offset = EX_Y_OFFSET,
	.x_scale = EX_X_SCALE,
	.y_scale = EX_Y_SCALE,
};

static void touch_lock(void)
{
	cpu_atomic_start();
}

static void touch_unlock(void)
{
	cpu_atomic_end();
}

static int pen_down(void)
{
	/* ROM32A Touch_IsPenDownDebounced(). */
	for(int i = 0; i < 5; i++)
		if(PEN_PORT & 1)
			return 0;
	return 1;
}

static int release_latched;

static struct {
	int xflip, yflip;
	int last_x, last_y;
	int down;
	int rejected;
	int pending, pending_x, pending_y;
	int raw_x, raw_y;
	uint32_t last_good_tick;
} touch_state;

static void load_calibration(void)
{
	if(calibration_ready)
		return;
	struct exword_touch_calibration c = {
		.x_offset = OS_TOUCH_CALIB[0],
		.y_offset = OS_TOUCH_CALIB[1],
		.x_scale = OS_TOUCH_CALIB[2],
		.y_scale = OS_TOUCH_CALIB[3],
		.source = EXWORD_TOUCH_CALIB_OS,
	};
	if(c.x_offset >= 0 && c.x_offset <= 0xfff &&
	   c.y_offset >= 0 && c.y_offset <= 0xfff &&
	   c.x_scale > 0 && c.y_scale > 0)
		calibration = c;
	calibration_ready = 1;
}

void touch_exword_get_calibration(struct exword_touch_calibration *out)
{
	touch_lock();
	load_calibration();
	if(out)
		*out = calibration;
	touch_unlock();
}

void touch_exword_get_last_scan(struct exword_touch_debug *out)
{
	if(out)
		*out = debug_scan;
}

void touch_exword_calibrate(int xmin, int xmax, int ymin, int ymax,
	int xflip, int yflip)
{
	if(xmin >= xmax || ymin >= ymax)
		return;
	int xscale = (xmax - xmin) * 256 / EX_X_TARGET;
	int yscale = (ymax - ymin) * 256 / EX_Y_TARGET;
	if(xscale <= 0 || yscale <= 0)
		return;
	calibration = (struct exword_touch_calibration) {
		.x_offset = xmin,
		.y_offset = ymin,
		.x_scale = xscale,
		.y_scale = yscale,
		.source = EXWORD_TOUCH_CALIB_CUSTOM,
	};
	calibration_ready = 1;
	touch_state.xflip = xflip;
	touch_state.yflip = yflip;
}

static int wait_flag(uint8_t flags)
{
	while(iic_budget > 0) {
		iic_budget--;
		uint8_t status = IIC_STAT;
		/* Arbitration loss on failed transaction. */
		if(status & 8)
			return 0;
		if(status & flags)
			return 1;
	}
	return 0;
}

static int wait_idle(void)
{
	/* ROM32A IIC_WaitStop(): wait for ICSR.4 "BUSY"  to clear. */
	while(iic_budget > 0) {
		iic_budget--;
		if(!(IIC_STAT & 0x10))
			return 1;
	}
	return 0;
}

static void i2c_begin(void)
{
	IIC_CTRL |= 0x80;
	if((FRQCR & 15) == 3) {
		IIC_LOW = 0x12;
		IIC_HIGH = 0x0c;
	}
	else {
		IIC_LOW = 0x25;
		IIC_HIGH = 0x19;
	}
	IIC_STAT &= 0xf1;
}

static int i2c_start(void)
{
	IIC_INT = 3;
	IIC_CTRL = 0x94;
	if(!wait_flag(1))
		return 0;
	IIC_INT = 2;
	return 1;
}

static int i2c_send(uint8_t byte, uint8_t control)
{
	IIC_DATA = byte;
	if(control)
		IIC_CTRL = control;
	if(control == 0x81) {
		IIC_STAT &= ~2;
		if(!wait_flag(0x0a))
			return 0;
		/* ROM32A IIC_TransferByte(mode=2): enable DTE for RX. */
		IIC_INT = 3;
	}
	IIC_STAT &= ~2;
	return wait_flag(0x0a);
}

static void i2c_end(void)
{
	IIC_INT = 0;
	IIC_LOW = 0;
	IIC_HIGH = 0;
	IIC_CTRL &= 0x7f;
}

static int touch_command(uint8_t command)
{
	i2c_begin();
	if(!i2c_start() || !i2c_send(0x90, 0) ||
	   !i2c_send(command, 0x90)) {
		i2c_end();
		return 0;
	}
	IIC_STAT &= ~2;
	int ok = wait_idle();
	i2c_end();
	return ok;
}

static int touch_read_word(uint16_t *out)
{
	uint8_t high, low;

	i2c_begin();
	if(!i2c_start() || !i2c_send(0x91, 0x81))
		goto failed;

	IIC_STAT &= ~2;
	if(!wait_flag(1))
		goto failed;
	high = IIC_DATA;

	if(!wait_flag(0x0a))
		goto failed;

	IIC_CTRL = 0xc0;
	IIC_STAT &= ~2;
	if(!wait_flag(1))
		goto failed;
	low = IIC_DATA;
	if(!wait_idle())
		goto failed;

	i2c_end();
	*out = ((uint16_t)high << 8) | low;
	return 1;

failed:
	i2c_end();
	return 0;
}

static void touch_prepare(void)
{
	if(touch_ready)
		return;

	touch_lock();
	load_calibration();

	saved_pen_ctrl = PEN_CTRL;
	saved_iic_ctrl = IIC_CTRL;
	saved_iic_int = IIC_INT;
	saved_iic_low = IIC_LOW;
	saved_iic_high = IIC_HIGH;

	iic_budget = IIC_LIMIT;
	(void)touch_command(0x72);
	uint16_t discard;
	(void)touch_command(0xc0);
	(void)touch_read_word(&discard);
	PEN_CTRL = (PEN_CTRL & ~3) | 2;
	touch_ready = 1;
	touch_unlock();
}

void touch_exword_set_fast(int enabled)
{
	fast_touch = !!enabled;
	touch_state.pending = 0;
	touch_state.rejected = 0;
}

void touch_exword_note_contact(void)
{
	if(touch_state.down && !pen_down())
		release_latched = 1;
}

void touch_exword_set_stabilizer(int level)
{
	if(level < 0) level = 0;
	if(level > 4) level = 4;
	stabilize_level = level;
	exword_touch_filter_reset(&touch_filter);
}

void touch_exword_quit(void)
{
	fast_touch = 0;
	stabilize_level = 0;
	exword_touch_filter_reset(&touch_filter);
	if(!touch_ready)
		return;

	touch_lock();
	iic_budget = IIC_LIMIT;
	(void)touch_command(0x70);
	IIC_INT = 0;
	IIC_CTRL = 0;
	IIC_STAT &= 0xf1;

	IIC_LOW = saved_iic_low;
	IIC_HIGH = saved_iic_high;
	IIC_CTRL = saved_iic_ctrl;
	PEN_CTRL = saved_pen_ctrl;
	IIC_INT = saved_iic_int;

	touch_state.down = touch_state.rejected = touch_state.pending = 0;
	touch_state.last_good_tick = 0;
	release_latched = 0;
	touch_ready = 0;
	touch_unlock();
}

gint_driver_t drv_touch = {
	.name = "TOUCH",
	.unbind = touch_exword_quit,
	.flags = GINT_DRV_SHARED,
};
GINT_DECLARE_DRIVER(24, drv_touch);

static int filter_samples(uint16_t samples[5], int tolerance,
	int low, int high, int *value)
{
	int imin = 0, imax = 0;

	for(int i = 1; i < 5; i++) {
		if(samples[i] < samples[imin])
			imin = i;
		if(samples[i] > samples[imax])
			imax = i;
	}

	int avg = -1, previous = -1;
	for(int i = 0; i < 5; i++) {
		if(i == imin || i == imax)
			continue;
		if(samples[i] < low || samples[i] > high)
			return 0;
		/* ROM compares successive retained samples, not their average. */
		int delta = samples[i] - previous;
		if(previous >= 0 && (delta > tolerance || delta < -tolerance))
			return 0;
		avg = (avg < 0) ? samples[i] : (avg + samples[i]) / 2;
		previous = samples[i];
	}
	*value = avg;
	return avg >= 0;
}

static int touch_axis_fast(uint8_t command, int tolerance,
	int low, int high, int *value)
{
	uint16_t discard, samples[3];
	if(!touch_command(command) || !touch_read_word(&discard))
		return 0;
	for(int i = 0; i < 3; i++) {
		if(!touch_read_word(&samples[i]))
			return 0;
		samples[i] >>= 4;
	}
	int a = samples[0], b = samples[1], c = samples[2];
	if(a > b) { int t = a; a = b; b = t; }
	if(b > c) { int t = b; b = c; c = t; }
	if(a > b) { int t = a; a = b; b = t; }
	if(a < low || c > high || c-a > tolerance)
		return 0;
	*value = b;
	return 1;
}

static int touch_axis(uint8_t command, int tolerance,
	int low, int high, int *value)
{
	uint16_t samples[5], discard;
	if(!touch_command(command) || !touch_read_word(&discard))
		return 0;

	for(int i = 0; i < 5; i++) {
		if(!touch_read_word(&samples[i]))
			return 0;
		samples[i] >>= 4;
	}
	return filter_samples(samples, tolerance, low, high, value);
}

static int normalize_raw(int n, int offset, int scale, int extent, int flip)
{
	/* calibration already extrapolates to pixel zero. */
	int p = (n - offset) * 256 / scale;
	return flip ? extent - p : p;
}

static int clamp_screen(int p, int size)
{
	if(p < 0)
		return 0;
	if(p >= size)
		return size - 1;
	return p;
}

static key_event_t touch_release(void)
{
	key_event_t ev = { .type = KEYEV_NONE };
	if(touch_state.down) {
		ev.type = KEYEV_TOUCH_UP;
		ev.x = touch_state.last_x;
		ev.y = touch_state.last_y;
	}
	touch_state.down = 0;
	touch_state.pending = 0;
	touch_state.rejected = 0;
	touch_state.last_good_tick = 0;
	exword_touch_filter_reset(&touch_filter);
	return ev;
}

static key_event_t touch_reject(void)
{
	key_event_t ev = { .type = KEYEV_NONE };
	debug_scan.rejected_scans++;
	if(++touch_state.rejected < (fast_touch ? 3 : 2))
		return ev;
	return touch_release();
}

key_event_t touch_scan(void)
{
	touch_prepare();
	if(release_latched) {
		release_latched = 0;
		debug_scan.valid = 0;
		debug_scan.pen_down = 0;
		return touch_release();
	}
	key_event_t ev = { .type = KEYEV_NONE };
	int raw_x = 0, raw_y = 0, down = 0;

	debug_scan.pen_down = pen_down();
	debug_scan.valid = 0;
	if(!debug_scan.pen_down)
		return touch_release();

	uint32_t now = (fast_touch || stabilize_level) ? rtc_ticks() : 0;
	if(fast_touch && touch_state.down && touch_state.last_good_tick) {
		uint32_t gap = now >= touch_state.last_good_tick ?
			now - touch_state.last_good_tick :
			11059200u - touch_state.last_good_tick + now;
		if(gap > 12)
			return touch_release();
	}

	for(int attempt = 0; attempt < 2; attempt++) {
		int sample_x = 0, sample_y = 0;
		touch_lock();
		iic_budget = IIC_LIMIT;
		int quick = fast_touch && attempt == 0;
		int x_ok = quick ? touch_axis_fast(0xc4, 0x50, 10, 0xff5, &sample_x) :
			touch_axis(0xc4, 0x50, 10, 0xff5, &sample_x);
		int y_ok = x_ok && iic_budget > 0 && (quick ?
			touch_axis_fast(0xd4, 0x70, 14, 0xff1, &sample_y) :
			touch_axis(0xd4, 0x70, 14, 0xff1, &sample_y));
		uint16_t discard;
		if(iic_budget == 0)
			iic_budget = IIC_LIMIT / 10;
		int powerdown_ok = touch_command(0xc0) &&
			touch_read_word(&discard);
		debug_scan.pen_down = pen_down();
		touch_unlock();

		if(!debug_scan.pen_down)
			return touch_release();

		if(x_ok && y_ok && powerdown_ok) {
			if(!down) {
				raw_x = sample_x;
				raw_y = sample_y;
			}
			else if(sample_x - raw_x > -201 && sample_x - raw_x < 201 &&
				sample_y - raw_y > -201 && sample_y - raw_y < 201) {
				raw_x = (raw_x + sample_x) / 2;
				raw_y = (raw_y + sample_y) / 2;
			}
			down = 1;
			if(fast_touch)
				break;
		}
	}
	if(!down)
		return touch_reject();
	if(fast_touch && !pen_down()) {
		debug_scan.pen_down = 0;
		return touch_release();
	}
	int x = normalize_raw(raw_x, calibration.x_offset, calibration.x_scale,
		EX_X_TARGET, touch_state.xflip);
	int y = normalize_raw(raw_y, calibration.y_offset, calibration.y_scale,
		EX_Y_TARGET, touch_state.yflip);
	if(fast_touch && (x < -8 || x >= DWIDTH + 8 ||
		y < -8 || y >= DHEIGHT + 8))
		return touch_reject();

	x = clamp_screen(x, DWIDTH);
	y = clamp_screen(y, DHEIGHT);
	if(fast_touch && touch_state.down) {
		int dx=x-touch_state.raw_x, dy=y-touch_state.raw_y;
		if(dx < -96 || dx > 96 || dy < -96 || dy > 96) {
			int px=x-touch_state.pending_x, py=y-touch_state.pending_y;
			if(touch_state.pending && px >= -24 && px <= 24 &&
				py >= -24 && py <= 24)
				return touch_release();
			touch_state.pending = 1;
			touch_state.pending_x = x;
			touch_state.pending_y = y;
			debug_scan.rejected_scans++;
			return ev;
		}
	}
	touch_state.pending = 0;
	touch_state.rejected = 0;
	debug_scan.raw_x = raw_x;
	debug_scan.raw_y = raw_y;
	debug_scan.mapped_x = x;
	debug_scan.mapped_y = y;
	touch_state.raw_x = x;
	touch_state.raw_y = y;
	if(!touch_state.down)
		exword_touch_filter_reset(&touch_filter);
	if(stabilize_level)
		exword_touch_filter_apply(&touch_filter, stabilize_level, now, &x, &y);
	debug_scan.screen_x = x;
	debug_scan.screen_y = y;
	debug_scan.valid = 1;
	debug_scan.accepted_scans++;
	if(!touch_state.down)
		ev.type = KEYEV_TOUCH_DOWN;
	else if(x - touch_state.last_x <= -2 || x - touch_state.last_x >= 2 ||
		y - touch_state.last_y <= -2 || y - touch_state.last_y >= 2)
		ev.type = KEYEV_TOUCH_DRAG;
	if(ev.type != KEYEV_NONE) {
		touch_state.last_x = x;
		touch_state.last_y = y;
		ev.x = x;
		ev.y = y;
	}
	touch_state.down = 1;
	touch_state.last_good_tick = now;
	return ev;
}

#endif
