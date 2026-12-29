// SPDX-License-Identifier: GPL-2.0
/*
 * Realtek RTD1185 "Jupiter" framebuffer: an OSD window of the video
 * firmware, shown on HDMI.
 *
 * The display hardware is driven by the video firmware on its own CPU. This
 * driver hands it a buffer and asks for a graphics window over the whole
 * screen, with the same calls the vendor 2.6.12 "venusfb" makes: set the
 * mixer buffer, 720p60, HDMI on, background, canvas, create window, draw
 * window. After that the firmware scans the buffer out by itself.
 *
 * Memory comes from a reserved-memory region (memory-region property):
 * the frame first, then the firmware's SD mixer buffer.
 *
 * Pixel format: 32 bits, bytes in memory A, R, G, B.
 */
#include <linux/fb.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/soc/realtek/rtd1185-rpc.h>

#include <asm/addrspace.h>

#define FB_XRES		1280
#define FB_YRES		720
#define FB_PITCH	(FB_XRES * 4)
#define FB_SIZE		(FB_PITCH * FB_YRES)
#define FB_MEM		PAGE_ALIGN(FB_SIZE)
#define MIXER2_SIZE	PAGE_ALIGN(720 * 576 * 6)
#define PARAM_SIZE	PAGE_SIZE

#define VO_S_OK				0x10000000

#define VO_CMD_CONFIG_VIDEO_STANDARD	0
#define VO_CMD_CONFIG_HDMI		1
#define VO_CMD_SET_MIXER2_BUFFER	2
#define VO_CMD_CONFIG_GRAPHIC_CANVAS	3
#define VO_CMD_CREATE_GRAPHIC_WIN	4
#define VO_CMD_DELETE_GRAPHIC_WIN	7
#define VO_CMD_DRAW_GRAPHIC_WIN		8
#define VO_CMD_SET_BKGRND		12

#define VO_STANDARD_HDTV_720P_60	13
#define VO_HDMI_ON			1
#define VO_HDMI_AUDIO_32K		1
#define VO_HDMI_RGB444			0
#define VO_GRAPHIC_OSD			0
#define VO_OSD_COLOR_FORMAT_ARGB8888	7
#define VO_OSD_COLOR_RGB		0
#define VO_GRAPHIC_SEQUENTIAL		1

/* Parameter blocks, laid out as the firmware's C structures (big-endian) */
struct vo_config_video_standard {
	__be32 standard;
	u8 en_prog;
	u8 en_dif;
	u8 en_comp_rgb;
	__be32 ped_type;
	__be32 data_int0;
	__be32 data_int1;
};

struct vo_config_hdmi {
	__be32 hdmi_mode;
	__be32 audio_sample_freq;
	__be32 color_fmt;
	u8 audio_channel_count;
};

struct vo_set_bkgrnd {
	u8 c1, c2, c3, is_rgb;
	u8 bg_enable;
};

struct vo_rectangle {
	__be16 x, y, width, height;
};

struct vo_config_graphic_canvas {
	__be32 plane;
	struct vo_rectangle src_win;
	struct vo_rectangle disp_win;
	u8 go;
};

struct vo_create_graphic_win {
	__be32 plane;
	struct vo_rectangle win_pos;
	__be32 color_fmt;
	__be32 rgb_order;
	__be32 color_key;
	u8 alpha;
	u8 reserved;
};

struct vo_draw_graphic_win {
	__be32 plane;
	__be16 win_id;
	__be32 storage_mode;
	u8 palette_index;
	u8 compressed;
	u8 interlace_frame;
	u8 bottom_field;
	__be16 start_x[4];
	__be16 start_y[4];
	__be16 img_pitch[4];
	__be32 p_image[4];
	u8 reserved;
	u8 go;
};

struct vo_delete_graphic_win {
	__be32 plane;
	__be16 win_id;
	u8 go;
};

struct rtd1185fb {
	struct device *dev;
	phys_addr_t mem_phys;
	void *param;		/* KSEG1 view of the parameter page */
	u32 win_id;
	bool have_win;
	u32 pseudo_palette[16];
};

/* one firmware call whose parameter block is already in par->param */
static int vo_call(struct rtd1185fb *par, u32 cmd, const char *what, u32 *res)
{
	u32 r;
	int ret;

	ret = rtd1185_rpc_call(RTD1185_RPC_VIDEO, cmd, (u32)par->param, 0, &r);
	if (ret)
		return ret;
	if (res) {
		*res = r;
	} else if (r != VO_S_OK) {
		dev_err(par->dev, "%s: firmware said %08x\n", what, r);
		return -EIO;
	}

	return 0;
}

static int rtd1185fb_show(struct rtd1185fb *par)
{
	phys_addr_t mixer_phys = par->mem_phys + FB_MEM;
	struct vo_config_video_standard *std = par->param;
	struct vo_config_hdmi *hdmi = par->param;
	struct vo_set_bkgrnd *bg = par->param;
	struct vo_config_graphic_canvas *cv = par->param;
	struct vo_create_graphic_win *cw = par->param;
	struct vo_draw_graphic_win *dw = par->param;
	u32 res;
	int ret;

	/* the mixer buffer goes by its KSEG0 address, not through the page */
	ret = rtd1185_rpc_call(RTD1185_RPC_VIDEO, VO_CMD_SET_MIXER2_BUFFER,
			       CKSEG0ADDR(mixer_phys), 0, &res);
	if (ret)
		return ret;
	if (res != VO_S_OK) {
		dev_err(par->dev, "mixer buffer: firmware said %08x\n", res);
		return -EIO;
	}

	memset(par->param, 0, PARAM_SIZE);
	std->standard = cpu_to_be32(VO_STANDARD_HDTV_720P_60);
	ret = vo_call(par, VO_CMD_CONFIG_VIDEO_STANDARD, "video standard", NULL);
	if (ret)
		return ret;

	memset(par->param, 0, PARAM_SIZE);
	hdmi->hdmi_mode = cpu_to_be32(VO_HDMI_ON);
	hdmi->audio_sample_freq = cpu_to_be32(VO_HDMI_AUDIO_32K);
	hdmi->color_fmt = cpu_to_be32(VO_HDMI_RGB444 << 5);
	hdmi->audio_channel_count = 2;
	ret = vo_call(par, VO_CMD_CONFIG_HDMI, "HDMI", NULL);
	if (ret)
		return ret;

	memset(par->param, 0, PARAM_SIZE);
	bg->c1 = 16;
	bg->c2 = 128;
	bg->c3 = 128;
	bg->is_rgb = 0;
	bg->bg_enable = 1;
	ret = vo_call(par, VO_CMD_SET_BKGRND, "background", NULL);
	if (ret)
		return ret;

	memset(par->param, 0, PARAM_SIZE);
	cv->plane = cpu_to_be32(VO_GRAPHIC_OSD);
	cv->src_win.width = cpu_to_be16(FB_XRES);
	cv->src_win.height = cpu_to_be16(FB_YRES);
	cv->disp_win.x = cpu_to_be16(40);
	cv->disp_win.y = cpu_to_be16(20);
	cv->disp_win.width = cpu_to_be16(FB_XRES - 80);
	cv->disp_win.height = cpu_to_be16(FB_YRES - 40);
	ret = vo_call(par, VO_CMD_CONFIG_GRAPHIC_CANVAS, "canvas", NULL);
	if (ret)
		return ret;

	memset(par->param, 0, PARAM_SIZE);
	cw->plane = cpu_to_be32(VO_GRAPHIC_OSD);
	cw->win_pos.width = cpu_to_be16(FB_XRES);
	cw->win_pos.height = cpu_to_be16(FB_YRES);
	cw->color_fmt = cpu_to_be32(VO_OSD_COLOR_FORMAT_ARGB8888);
	cw->rgb_order = cpu_to_be32(VO_OSD_COLOR_RGB);
	cw->color_key = cpu_to_be32(0xffffffff);
	cw->alpha = 0xff;
	ret = vo_call(par, VO_CMD_CREATE_GRAPHIC_WIN, "create window", &res);
	if (ret)
		return ret;
	if (res == 0xffffffff) {
		dev_err(par->dev, "the firmware refused the window\n");
		return -EIO;
	}
	par->win_id = res;
	par->have_win = true;

	memset(par->param, 0, PARAM_SIZE);
	dw->plane = cpu_to_be32(VO_GRAPHIC_OSD);
	dw->win_id = cpu_to_be16(par->win_id);
	dw->storage_mode = cpu_to_be32(VO_GRAPHIC_SEQUENTIAL);
	dw->palette_index = 0xff;
	dw->img_pitch[0] = cpu_to_be16(FB_PITCH);
	dw->p_image[0] = cpu_to_be32(par->mem_phys);
	dw->go = 1;
	ret = vo_call(par, VO_CMD_DRAW_GRAPHIC_WIN, "draw window", NULL);
	if (ret)
		return ret;

	dev_info(par->dev, "window %u on HDMI, %ux%u, 32 bpp\n", par->win_id,
		 FB_XRES, FB_YRES);

	return 0;
}

static void rtd1185fb_hide(struct rtd1185fb *par)
{
	struct vo_delete_graphic_win *del = par->param;
	u32 res;

	if (!par->have_win)
		return;
	memset(par->param, 0, PARAM_SIZE);
	del->plane = cpu_to_be32(VO_GRAPHIC_OSD);
	del->win_id = cpu_to_be16(par->win_id);
	del->go = 1;
	vo_call(par, VO_CMD_DELETE_GRAPHIC_WIN, "delete window", NULL);
	/* stop the firmware writing into the mixer buffer too */
	rtd1185_rpc_call(RTD1185_RPC_VIDEO, VO_CMD_SET_MIXER2_BUFFER, 0, 0, &res);
	par->have_win = false;
}

static int rtd1185fb_setcolreg(unsigned int regno, unsigned int red,
			       unsigned int green, unsigned int blue,
			       unsigned int transp, struct fb_info *info)
{
	u32 *pal = info->pseudo_palette;

	if (regno >= 16)
		return -EINVAL;
	/* bytes A,R,G,B in memory = A in bits 0-7 of a little-endian word */
	pal[regno] = 0xff | ((red >> 8) << 8) | ((green >> 8) << 16) |
		     ((blue >> 8) << 24);

	return 0;
}

static const struct fb_ops rtd1185fb_ops = {
	.owner = THIS_MODULE,
	FB_DEFAULT_IOMEM_OPS,
	.fb_setcolreg = rtd1185fb_setcolreg,
};

static int rtd1185fb_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np;
	struct rtd1185fb *par;
	struct fb_info *info;
	struct resource res;
	int ret;

	/* the firmware channel has to be there first */
	if (!rtd1185_rpc_ready())
		return -EPROBE_DEFER;

	np = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (!np)
		return -ENODEV;
	ret = of_address_to_resource(np, 0, &res);
	of_node_put(np);
	if (ret)
		return ret;
	if (resource_size(&res) < FB_MEM + MIXER2_SIZE + PARAM_SIZE)
		return -ENOMEM;

	info = framebuffer_alloc(sizeof(*par), dev);
	if (!info)
		return -ENOMEM;
	par = info->par;
	par->dev = dev;
	par->mem_phys = res.start;
	par->param = (void *)CKSEG1ADDR(res.start + FB_MEM + MIXER2_SIZE);

	/* uncached, like the vendor driver: what is written is what is shown */
	info->screen_base = (void __iomem *)CKSEG1ADDR(res.start);
	info->screen_size = FB_SIZE;
	memset_io(info->screen_base, 0, FB_MEM + MIXER2_SIZE + PARAM_SIZE);

	strscpy(info->fix.id, "rtd1185fb", sizeof(info->fix.id));
	info->fix.type = FB_TYPE_PACKED_PIXELS;
	info->fix.visual = FB_VISUAL_TRUECOLOR;
	info->fix.line_length = FB_PITCH;
	info->fix.smem_start = res.start;
	info->fix.smem_len = FB_MEM;
	info->fix.accel = FB_ACCEL_NONE;

	info->var.xres = FB_XRES;
	info->var.yres = FB_YRES;
	info->var.xres_virtual = FB_XRES;
	info->var.yres_virtual = FB_YRES;
	info->var.bits_per_pixel = 32;
	info->var.transp.offset = 0;
	info->var.transp.length = 8;
	info->var.red.offset = 8;
	info->var.red.length = 8;
	info->var.green.offset = 16;
	info->var.green.length = 8;
	info->var.blue.offset = 24;
	info->var.blue.length = 8;
	info->var.activate = FB_ACTIVATE_NOW;
	info->var.height = -1;
	info->var.width = -1;
	info->var.vmode = FB_VMODE_NONINTERLACED;

	info->fbops = &rtd1185fb_ops;
	info->pseudo_palette = par->pseudo_palette;

	ret = rtd1185fb_show(par);
	if (ret) {
		dev_err(dev, "could not set up the display: %d\n", ret);
		rtd1185fb_hide(par);
		goto err_release;
	}

	ret = register_framebuffer(info);
	if (ret) {
		rtd1185fb_hide(par);
		goto err_release;
	}
	platform_set_drvdata(pdev, info);

	return 0;

err_release:
	framebuffer_release(info);
	return ret;
}

static void rtd1185fb_shutdown(struct platform_device *pdev)
{
	struct fb_info *info = platform_get_drvdata(pdev);

	if (info)
		rtd1185fb_hide(info->par);
}

static const struct of_device_id rtd1185fb_of_match[] = {
	{ .compatible = "realtek,rtd1185-fb" },
	{}
};
MODULE_DEVICE_TABLE(of, rtd1185fb_of_match);

static struct platform_driver rtd1185fb_driver = {
	.probe = rtd1185fb_probe,
	.shutdown = rtd1185fb_shutdown,
	.driver = {
		.name = "rtd1185fb",
		.of_match_table = rtd1185fb_of_match,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(rtd1185fb_driver);
