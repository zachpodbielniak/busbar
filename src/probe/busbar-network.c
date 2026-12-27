/* busbar-network.c - network links: speed, duplex, errors and Wi-Fi
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 */

#include "probe/busbar-part-private.h"

#include <errno.h>
#include <linux/ethtool.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#define NET "/sys/class/net"

/* The fastest of the link modes in @mask, which is @words long. */
static guint
fastest_mode(
	const guint32 *mask,
	guint          words
){
	static const struct { guint bit; guint mbps; } modes[] =
	{
		{ ETHTOOL_LINK_MODE_10baseT_Half_BIT, 10 }, { ETHTOOL_LINK_MODE_10baseT_Full_BIT, 10 },
		{ ETHTOOL_LINK_MODE_100baseT_Half_BIT, 100 }, { ETHTOOL_LINK_MODE_100baseT_Full_BIT, 100 },
		{ ETHTOOL_LINK_MODE_1000baseT_Half_BIT, 1000 }, { ETHTOOL_LINK_MODE_1000baseT_Full_BIT, 1000 },
		{ ETHTOOL_LINK_MODE_1000baseKX_Full_BIT, 1000 }, { ETHTOOL_LINK_MODE_1000baseX_Full_BIT, 1000 },
		{ ETHTOOL_LINK_MODE_2500baseX_Full_BIT, 2500 }, { ETHTOOL_LINK_MODE_2500baseT_Full_BIT, 2500 },
		{ ETHTOOL_LINK_MODE_5000baseT_Full_BIT, 5000 }, { ETHTOOL_LINK_MODE_10000baseT_Full_BIT, 10000 },
		{ ETHTOOL_LINK_MODE_10000baseKR_Full_BIT, 10000 }, { ETHTOOL_LINK_MODE_10000baseCR_Full_BIT, 10000 },
		{ ETHTOOL_LINK_MODE_10000baseSR_Full_BIT, 10000 }, { ETHTOOL_LINK_MODE_10000baseLR_Full_BIT, 10000 },
		{ ETHTOOL_LINK_MODE_25000baseCR_Full_BIT, 25000 }, { ETHTOOL_LINK_MODE_25000baseSR_Full_BIT, 25000 },
		{ ETHTOOL_LINK_MODE_40000baseCR4_Full_BIT, 40000 }, { ETHTOOL_LINK_MODE_40000baseSR4_Full_BIT, 40000 },
		{ ETHTOOL_LINK_MODE_50000baseCR2_Full_BIT, 50000 }, { ETHTOOL_LINK_MODE_100000baseCR4_Full_BIT, 100000 },
		{ ETHTOOL_LINK_MODE_100000baseSR4_Full_BIT, 100000 }
	};
	guint best = 0;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(modes); i++)
		if (modes[i].bit / 32 < words && (mask[modes[i].bit / 32] >> (modes[i].bit % 32) & 1) != 0)
			best = MAX(best, modes[i].mbps);
	return best;
}

/* What the adapter supports and what the other end offers: a read any
 * user may make.  It is what tells a slow router from a bad cable. */
static void
read_link_modes(
	BusbarNetLink *link
){
	/* the settings, then three masks of up to 127 words each */
	union
	{
		struct ethtool_link_settings settings;
		guint32 space[sizeof(struct ethtool_link_settings) / 4 + 3 * 127];
	} request;
	struct ifreq ifr;
	const guint32 *masks;
	gint words;
	gint fd;

	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return;
	memset(&ifr, 0, sizeof ifr);
	memset(&request, 0, sizeof request);
	g_strlcpy(ifr.ifr_name, link->interface, sizeof ifr.ifr_name);
	ifr.ifr_data = (char *)&request;
	request.settings.cmd = ETHTOOL_GLINKSETTINGS;
	/* the first call answers with the size it wants, as a negative number */
	if (ioctl(fd, SIOCETHTOOL, &ifr) == 0 && request.settings.link_mode_masks_nwords < 0)
	{
		words = -request.settings.link_mode_masks_nwords;
		memset(&request, 0, sizeof request);
		request.settings.cmd = ETHTOOL_GLINKSETTINGS;
		request.settings.link_mode_masks_nwords = (gint8)words;
		if (ioctl(fd, SIOCETHTOOL, &ifr) == 0 && request.settings.link_mode_masks_nwords == words)
		{
			masks = request.space + sizeof(struct ethtool_link_settings) / 4;
			link->max_mbps = fastest_mode(masks, (guint)words);
			link->partner_mbps = fastest_mode(masks + 2 * words, (guint)words);
		}
	}
	close(fd);
}

/* `iw dev IF link`, which only reports the current association. */
static void
read_wifi(
	BusbarSource  *source,
	BusbarNetLink *link
){
	g_autoptr(GSubprocess) process = NULL;
	g_autoptr(GSubprocessLauncher) launcher = NULL;
	g_autofree gchar *program = g_find_program_in_path("iw");
	g_autofree gchar *text = NULL;

	/* it is often in a folder that only root has on its path */
	if (program == NULL)
		program = g_strdup("/usr/sbin/iw");
	launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
	g_subprocess_launcher_setenv(launcher, "LC_ALL", "C", TRUE);
	process = g_subprocess_launcher_spawn(launcher, NULL, program, "dev", link->interface, "link", NULL);
	if (process == NULL)
		return;
	if (g_subprocess_communicate_utf8(process, NULL, source->cancellable, &text, NULL, NULL) && text != NULL)
		busbar_parse_iw_link(text, link);
	else
		g_subprocess_force_exit(process);
}

void
busbar_collect_network(
	BusbarSource *source,
	BusbarPart   *part
){
	g_autoptr(GPtrArray) names = busbar_source_list(source, NET);
	gboolean missing = FALSE;
	guint i;

	for (i = 0; i < names->len; i++)
	{
		const gchar *name = (const gchar *)g_ptr_array_index(names, i);
		g_autofree gchar *path = busbar_source_resolve(source, NET "/%s/device", name);
		g_autofree gchar *device = NULL;
		g_autofree gchar *id = NULL;
		g_autofree gchar *duplex = NULL;
		g_autofree gchar *state = NULL;
		BusbarNetLink *link;
		gint64 speed;

		/* containers, tunnels and bridges have no hardware behind them */
		if (path == NULL)
			continue;
		device = g_path_get_basename(path);
		if (strlen(device) == 12 && device[4] == ':' && device[10] == '.')
			id = g_strconcat("pci:", device, NULL);
		else if (strchr(device, '-') != NULL && strchr(device, ':') != NULL)
			id = g_strdup_printf("usb:%.*s", (gint)strcspn(device, ":"), device);
		else
			continue;

		link = busbar_net_link_new(name);
		link->is_wireless = busbar_source_exists(source, NET "/%s/phy80211", name) ||
		                    busbar_source_exists(source, NET "/%s/wireless", name);
		state = busbar_source_read(source, NET "/%s/operstate", name);
		link->is_up = busbar_source_read_int(source, 10, 0, NET "/%s/carrier", name) == 1 && g_strcmp0(state, "down") != 0;
		speed = busbar_source_read_int(source, 10, -1, NET "/%s/speed", name);
		if (link->is_up && speed > 0 && speed < 1000000)
			link->mbps = (guint)speed;
		duplex = busbar_source_read(source, NET "/%s/duplex", name);
		if (link->is_up && !link->is_wireless)
			link->duplex = g_strcmp0(duplex, "full") == 0 ? 2 : g_strcmp0(duplex, "half") == 0 ? 1 : 0;
#define COUNT(file) ((guint64)MAX(busbar_source_read_int(source, 10, 0, NET "/%s/statistics/" file, name), 0))
		link->rx_packets = COUNT("rx_packets");
		link->tx_packets = COUNT("tx_packets");
		link->rx_errors = COUNT("rx_errors");
		link->tx_errors = COUNT("tx_errors");
#undef COUNT
		if (source->is_live && link->is_wireless && link->is_up)
		{
			read_wifi(source, link);
			missing |= link->mbps == 0;
		}
		else if (source->is_live && !link->is_wireless)
			read_link_modes(link);
		g_hash_table_replace(part->nets, g_strdup(id), link);
	}
	if (missing)
		g_ptr_array_add(part->notes, g_strdup("Wi-Fi speed and signal are not shown: the iw program is not installed."));
}
