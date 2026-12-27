/* busbar-parsers.c - the binary and text formats the collectors read
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * Pure functions.  Their input comes from devices and firmware, which can
 * be wrong or hostile, so every length is checked before it is used.
 */

#include "probe/busbar-part-private.h"

#include <stdlib.h>
#include <string.h>

static guint
get16(
	const guint8 *p
){
	return (guint)p[0] | (guint)p[1] << 8;
}

static guint32
get32(
	const guint8 *p
){
	return (guint32)p[0] | (guint32)p[1] << 8 | (guint32)p[2] << 16 | (guint32)p[3] << 24;
}

/* ── names ───────────────────────────────────────────────────────────── */

/* "X SCSI Disk Device" -> "X"; runs of spaces become one. */
gchar *
busbar_tidy_name(
	const gchar *name
){
	static const gchar * const tails[] = { " SCSI Disk Device", " USB Device", " ATA Device" };
	g_auto(GStrv) words = g_strsplit_set(name, " \t\r\n", -1);
	GString *out = g_string_new(NULL);
	guint i;

	for (i = 0; words[i] != NULL; i++)
		if (*words[i] != '\0')
			g_string_append_printf(out, "%s%s", out->len > 0 ? " " : "", words[i]);
	for (i = 0; i < G_N_ELEMENTS(tails); i++)
		if (g_str_has_suffix(out->str, tails[i]))
			g_string_truncate(out, out->len - strlen(tails[i]));
	return g_string_free_and_steal(out);
}

/* Firmware placeholders ("To be filled by O.E.M.") become NULL. */
gchar *
busbar_clean_firmware_text(
	const gchar *text
){
	g_autofree gchar *low = NULL;
	gchar *out;

	if (text == NULL)
		return NULL;
	out = g_strstrip(g_strdup(text));
	low = g_ascii_strdown(out, -1);
	if (*low == '\0' || strstr(low, "o.e.m") != NULL || g_str_has_prefix(low, "default string") ||
	    strstr(low, "unknown") != NULL || g_str_has_prefix(low, "not specified") || strcmp(low, "none") == 0 || strstr(low, "out of spec") != NULL ||
	    strspn(low, "0") == strlen(low))
		g_clear_pointer(&out, g_free);
	return out;
}

/* "MAG B850 TOMAHAWK MAX WIFI" -> "B850". */
gchar *
busbar_chipset_from_model(
	const gchar *model
){
	const gchar *p = model;

	while (p != NULL && *p != '\0')
	{
		gsize n = 0;

		while (g_ascii_isalnum(p[n]))
			n++;
		if ((n == 4 || n == 5) && strchr("ABHXZQW", p[0]) != NULL && g_ascii_isdigit(p[1]) &&
		    g_ascii_isdigit(p[2]) && g_ascii_isdigit(p[3]) && (n == 4 || g_ascii_isupper(p[4])))
			return g_strndup(p, n);
		p += n > 0 ? n : 1;
	}
	return NULL;
}

/* SMBIOS chassis types that are a portable computer. */
gboolean
busbar_chassis_is_portable(
	guint type
){
	type &= 0x7f;
	return (type >= 0x08 && type <= 0x0b) || type == 0x0e || (type >= 0x1e && type <= 0x20);
}

/* ── pci.ids and usb.ids ─────────────────────────────────────────────── */

/* The line that starts with @key and two spaces, at or after @from and
 * before @stop, which is NULL or where the search ends. */
static const gchar *
find_line(
	const gchar *from,
	const gchar *stop,
	const gchar *key
){
	gsize n = strlen(key);
	const gchar *p = from;

	while (p != NULL && *p != '\0' && (stop == NULL || p < stop))
	{
		if (strncmp(p, key, n) == 0)
			return p + n;
		p = strchr(p, '\n');
		if (p != NULL)
			p++;
	}
	return NULL;
}

static gchar *
line_text(
	const gchar *p
){
	return g_strstrip(g_strndup(p, strcspn(p, "\n")));
}

/* "Advanced Micro Devices, Inc. [AMD/ATI]" -> "AMD". */
static gchar *
short_vendor(
	const gchar *name
){
	static const gchar * const tails[] =
	{
		" Corporation", " Corp.", ", Inc.", " Inc.", " Co., Ltd.", " Co.,Ltd.", " Technology",
		" Semiconductor", " Electronics", " Ltd.", " GmbH", " AG", ", Ltd"
	};
	const gchar *open = strchr(name, '[');
	const gchar *close = strrchr(name, ']');
	gchar *out;
	guint i;

	if (open != NULL && close != NULL && close > open + 1)
		return g_strndup(open + 1, strcspn(open + 1, "/]"));
	out = g_strdup(name);
	for (i = 0; i < G_N_ELEMENTS(tails); i++)
	{
		gchar *at = strstr(out, tails[i]);

		if (at != NULL)
			*at = '\0';
	}
	return g_strstrip(out);
}

/* A vendor's short name, or NULL. */
gchar *
busbar_ids_vendor(
	const gchar *text,
	guint        vendor
){
	g_autofree gchar *key = g_strdup_printf("%04x  ", vendor);
	const gchar *at = find_line(text, NULL, key);
	g_autofree gchar *name = at != NULL ? line_text(at) : NULL;

	return name != NULL ? short_vendor(name) : NULL;
}

/* A readable name: "NVIDIA GeForce RTX 3070" from "NVIDIA Corporation" and
 * "GA104 [GeForce RTX 3070]"; NULL when the product is not listed. */
gchar *
busbar_ids_lookup(
	const gchar *text,
	guint        vendor,
	guint        product
){
	g_autofree gchar *vendor_key = g_strdup_printf("%04x  ", vendor);
	g_autofree gchar *product_key = g_strdup_printf("\t%04x  ", product);
	const gchar *at = find_line(text, NULL, vendor_key);
	const gchar *end;
	const gchar *found;
	g_autofree gchar *maker = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *low_name = NULL;
	g_autofree gchar *low_maker = NULL;
	gchar *open;
	gchar *close;

	if (at == NULL)
		return NULL;
	/* the vendor's products run to the next line that is not indented */
	end = strchr(at, '\n');
	while (end != NULL && (end[1] == '\t' || end[1] == '#'))
		end = strchr(end + 1, '\n');
	found = strchr(at, '\n');
	found = found != NULL ? find_line(found + 1, end, product_key) : NULL;
	if (found == NULL)
		return NULL;

	maker = busbar_ids_vendor(text, vendor);
	name = line_text(found);
	open = strchr(name, '[');
	close = strrchr(name, ']');
	if (open != NULL && close != NULL && close > open + 1)
	{
		gchar *inner = g_strndup(open + 1, (gsize)(close - open - 1));

		g_free(name);
		name = inner;
	}
	low_name = g_ascii_strdown(name, -1);
	low_maker = g_ascii_strdown(maker, -1);
	if (g_str_has_prefix(low_name, low_maker))
		return g_steal_pointer(&name);
	return g_strdup_printf("%s %s", maker, name);
}

/* ── USB ─────────────────────────────────────────────────────────────── */

/* The fastest link a BOS descriptor promises, in Mbps; 0 when it promises
 * nothing beyond USB 2.0.  USB 3.2, section 9.6.2. */
guint
busbar_parse_bos(
	const guint8 *data,
	gsize         length
){
	guint best = 0;
	gsize i = 5;

	while (i + 3 <= length)
	{
		gsize n = data[i];

		if (n < 3 || i + n > length)
			break;
		/* SuperSpeed: bit 3 of the speeds it supports is 5 Gbps */
		if (data[i + 1] == 0x10 && data[i + 2] == 0x03 && n >= 6 && (data[i + 4] & 0x08) != 0)
			best = MAX(best, 5000U);
		/* SuperSpeedPlus: one attribute for each sublink speed */
		if (data[i + 1] == 0x10 && data[i + 2] == 0x0a && n >= 12)
		{
			guint count = (data[i + 4] & 0x1fU) + 1;
			guint k;

			for (k = 0; k < count && 12 + (gsize)(k + 1) * 4 <= n; k++)
			{
				guint32 a = get32(data + i + 12 + (gsize)k * 4);
				guint unit = (a >> 4) & 3;
				guint mantissa = a >> 16;

				if (unit == 3 && mantissa <= 80)
					best = MAX(best, mantissa * 1000);
				else if (unit == 2)
					best = MAX(best, mantissa);
			}
		}
		i += n;
	}
	return best >= 5000 ? best : 0;
}

/* ── displays ────────────────────────────────────────────────────────── */

/* The monitor's name from its EDID (descriptor tag 0xfc). */
gchar *
busbar_parse_edid_name(
	const guint8 *data,
	gsize         length
){
	guint i;

	if (length < 128)
		return NULL;
	for (i = 0; i < 4; i++)
	{
		const guint8 *d = data + 54 + (gsize)i * 18;

		if (d[0] == 0 && d[1] == 0 && d[3] == 0xfc)
		{
			g_autofree gchar *raw = g_strndup((const gchar *)d + 5, 13);
			g_autofree gchar *text = NULL;

			raw[strcspn(raw, "\n")] = '\0';
			text = g_utf8_make_valid(raw, -1);
			g_strstrip(text);
			return *text != '\0' ? g_steal_pointer(&text) : NULL;
		}
	}
	return NULL;
}

/* ── Wi-Fi ───────────────────────────────────────────────────────────── */

/* `iw dev IF link`: rates, band, channel and signal. */
void
busbar_parse_iw_link(
	const gchar   *text,
	BusbarNetLink *link
){
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	guint i;

	for (i = 0; lines[i] != NULL; i++)
	{
		gchar *line = g_strstrip(lines[i]);

		if (g_str_has_prefix(line, "freq:"))
		{
			guint mhz = (guint)g_ascii_strtod(line + 5, NULL);

			g_clear_pointer(&link->band, g_free);
			link->channel = 0;
			if (mhz >= 2400 && mhz <= 2500)
			{
				link->band = g_strdup("2.4 GHz");
				link->channel = mhz == 2484 ? 14 : mhz >= 2412 ? (mhz - 2407) / 5 : 0;
			}
			else if (mhz >= 4900 && mhz <= 5900)
			{
				link->band = g_strdup("5 GHz");
				link->channel = mhz >= 5000 ? (mhz - 5000) / 5 : 0;
			}
			else if (mhz >= 5925 && mhz <= 7125)
			{
				link->band = g_strdup("6 GHz");
				link->channel = mhz >= 5955 ? (mhz - 5950) / 5 : 0;
			}
		}
		else if (g_str_has_prefix(line, "signal:"))
			link->signal_dbm = (gint)g_ascii_strtoll(line + 7, NULL, 10);
		else if (g_str_has_prefix(line, "rx bitrate:"))
			link->mbps = (guint)g_ascii_strtod(line + 11, NULL);
		else if (g_str_has_prefix(line, "tx bitrate:"))
		{
			link->tx_mbps = (guint)g_ascii_strtod(line + 11, NULL);
			g_free(link->standard);
			/* EHT and VHT hold "HT" too, so the newest is looked for first */
			link->standard = g_strdup(strstr(line, "EHT-MCS") != NULL ? "Wi-Fi 7 (802.11be)"
			                        : strstr(line, " HE-MCS") != NULL ? "Wi-Fi 6 (802.11ax)"
			                        : strstr(line, "VHT-MCS") != NULL ? "Wi-Fi 5 (802.11ac)"
			                        : strstr(line, "MCS") != NULL ? "Wi-Fi 4 (802.11n)" : NULL);
		}
	}
	if (link->mbps == 0)
		link->mbps = link->tx_mbps;
}

/* ── memory, from udev and from SMBIOS ───────────────────────────────── */

static void
module_free(
	gpointer data
){
	BusbarModule *module = (BusbarModule *)data;

	g_free(module->slot);
	g_free(module->bank);
	g_free(module->type);
	g_free(module->form);
	g_free(module->maker);
	g_free(module->part);
	g_free(module);
}

void
busbar_firmware_table_free(
	BusbarFirmwareTable *self
){
	g_ptr_array_unref(self->modules);
	g_clear_pointer(&self->board, busbar_board_free);
	g_free(self->socket);
	g_free(self);
}

static BusbarFirmwareTable *
firmware_table_new(void)
{
	BusbarFirmwareTable *self;

	self = g_new0(BusbarFirmwareTable, 1);
	self->modules = g_ptr_array_new_with_free_func(module_free);
	return self;
}

/* The maker behind a JEDEC code or a well-known part number, when the
 * firmware gives no name (common on desktop boards). */
static gchar *
memory_maker(
	const gchar *name,
	const gchar *part
){
	static const gchar * const codes[][2] =
	{
		{ "04CD", "G.Skill" }, { "CD04", "G.Skill" }, { "0198", "Kingston" }, { "9801", "Kingston" },
		{ "017A", "Kingston" }, { "029E", "Corsair" }, { "9E02", "Corsair" }, { "859B", "Crucial" },
		{ "9B85", "Crucial" }, { "059B", "Crucial" }, { "80CE", "Samsung" }, { "CE00", "Samsung" },
		{ "00CE", "Samsung" }, { "80AD", "SK hynix" }, { "AD00", "SK hynix" }, { "00AD", "SK hynix" },
		{ "802C", "Micron" }, { "2C00", "Micron" }, { "002C", "Micron" }, { "0B4F", "Team Group" },
		{ "4F0B", "Team Group" }, { "06C1", "ADATA" }, { "C106", "ADATA" }
	};
	static const gchar * const parts[][2] =
	{
		{ "F5-", "G.Skill" }, { "F4-", "G.Skill" }, { "F3-", "G.Skill" }, { "KF", "Kingston" },
		{ "KVR", "Kingston" }, { "HX", "Kingston" }, { "CM", "Corsair" }, { "BL", "Crucial" },
		{ "CT", "Crucial" }, { "TF", "Team Group" }, { "AX", "ADATA" }, { "M3", "Samsung" }
	};
	guint i;

	for (i = 0; name != NULL && i < G_N_ELEMENTS(codes); i++)
		if (g_ascii_strcasecmp(name, codes[i][0]) == 0)
			return g_strdup(codes[i][1]);
	if (name != NULL)
		return g_strdup(name);
	for (i = 0; part != NULL && i < G_N_ELEMENTS(parts); i++)
		if (g_ascii_strncasecmp(part, parts[i][0], strlen(parts[i][0])) == 0)
			return g_strdup(parts[i][1]);
	return NULL;
}

/* SMBIOS up to 3.0 gave the configured speed in MHz, and some boards still
 * do: DDR4-2133 shows as configured 1067.  It is doubled only when it is
 * half the rated speed and slower than the generation can run at, so a
 * real half-speed setting is still reported. */
static guint
configured_speed(
	const gchar *type,
	guint        rated,
	guint        configured
){
	guint slowest = g_strcmp0(type, "DDR3") == 0 ? 606 : g_strcmp0(type, "DDR4") == 0 ? 1250 : 0;

	if (configured > 0 && configured < slowest && configured * 2 + 1 >= rated && configured * 2 <= rated + 1)
		return rated;
	return configured;
}

static void
module_finish(
	BusbarModule *module
){
	g_autofree gchar *name = g_steal_pointer(&module->maker);

	module->maker = memory_maker(name, module->part);
	module->configured = configured_speed(module->type, module->rated, module->configured);
}

/* udev's record of the firmware table, which anyone may read:
 * "E:MEMORY_DEVICE_0_SIZE=68719476736". */
BusbarFirmwareTable *
busbar_parse_udev_memory(
	const gchar *text
){
	BusbarFirmwareTable *self = firmware_table_new();
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	g_autoptr(GHashTable) modules = NULL;
	guint i;

	/* the modules by number, until it is known which slots are filled */
	modules = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, module_free);
	for (i = 0; lines[i] != NULL; i++)
	{
		const gchar *line = lines[i];
		BusbarModule *module;
		g_autofree gchar *value = NULL;
		gchar *key;
		guint number;

		if (g_str_has_prefix(line, "E:MEMORY_ARRAY_NUM_DEVICES="))
			self->slots = (guint)g_ascii_strtoull(strchr(line, '=') + 1, NULL, 10);
		if (!g_str_has_prefix(line, "E:MEMORY_DEVICE_") || strchr(line, '=') == NULL)
			continue;
		number = (guint)g_ascii_strtoull(line + 16, &key, 10);
		if (*key != '_' || number > 1024)
			continue;
		module = (BusbarModule *)g_hash_table_lookup(modules, GUINT_TO_POINTER(number));
		if (module == NULL)
		{
			module = g_new0(BusbarModule, 1);
			g_hash_table_insert(modules, GUINT_TO_POINTER(number), module);
		}
		key++;
		value = busbar_clean_firmware_text(strchr(key, '=') + 1);
		if (value == NULL)
			continue;
#define TAKE(name, field) \
		if (g_str_has_prefix(key, name "=")) \
		{ \
			g_free(module->field); \
			module->field = g_steal_pointer(&value); \
			continue; \
		}
		TAKE("LOCATOR", slot)
		TAKE("BANK_LOCATOR", bank)
		TAKE("TYPE", type)
		TAKE("FORM_FACTOR", form)
		TAKE("MANUFACTURER", maker)
		TAKE("PART_NUMBER", part)
#undef TAKE
		if (g_str_has_prefix(key, "SIZE="))
			module->bytes = g_ascii_strtoull(value, NULL, 10);
		else if (g_str_has_prefix(key, "SPEED_MTS="))
			module->rated = (guint)g_ascii_strtoull(value, NULL, 10);
		else if (g_str_has_prefix(key, "CONFIGURED_SPEED_MTS="))
			module->configured = (guint)g_ascii_strtoull(value, NULL, 10);
	}
	for (i = 0; i <= 1024 && g_hash_table_size(modules) > 0; i++)
	{
		gpointer data = NULL;

		if (!g_hash_table_steal_extended(modules, GUINT_TO_POINTER(i), NULL, &data))
			continue;
		if (((BusbarModule *)data)->bytes == 0)
		{
			module_free(data);
			continue;
		}
		module_finish((BusbarModule *)data);
		g_ptr_array_add(self->modules, data);
	}
	return self;
}

/* The @index'th string after a structure, counted from 1. */
static gchar *
smbios_string(
	const guint8 *strings,
	const guint8 *end,
	guint         index
){
	const guint8 *p = strings;

	while (index > 1 && p < end && *p != 0)
	{
		p = (const guint8 *)memchr(p, 0, (gsize)(end - p));
		if (p == NULL)
			return NULL;
		p++;
		index--;
	}
	if (index == 0 || p >= end || *p == 0)
		return NULL;
	{
		g_autofree gchar *raw = g_strndup((const gchar *)p, (gsize)(end - p));
		g_autofree gchar *text = g_utf8_make_valid(raw, -1);

		return busbar_clean_firmware_text(text);
	}
}

static const gchar *
smbios_memory_type(
	guint code
){
	switch (code)
	{
	case 0x12: return "DDR";
	case 0x13: return "DDR2";
	case 0x18: return "DDR3";
	case 0x1a: return "DDR4";
	case 0x1b: return "LPDDR";
	case 0x1c: return "LPDDR2";
	case 0x1d: return "LPDDR3";
	case 0x1e: return "LPDDR4";
	case 0x22: return "DDR5";
	case 0x23: return "LPDDR5";
	default:   return NULL;
	}
}

static guint
smbios_slot_width(
	guint code
){
	static const guint widths[] = { 1, 2, 4, 8, 12, 16, 32 };

	return code >= 0x08 && code <= 0x0e ? widths[code - 0x08] : 0;
}

/* The firmware's own table, which only root may read.  DMTF DSP0134.
 * Serial numbers are in it and are never read out. */
BusbarFirmwareTable *
busbar_parse_smbios(
	const guint8 *data,
	gsize         length
){
	BusbarFirmwareTable *self = firmware_table_new();
	const guint8 *stop = data + length;
	gsize at = 0;

	self->board = busbar_board_new();
	while (at + 4 <= length)
	{
		const guint8 *f = data + at;
		guint type = f[0];
		gsize n = f[1];
		const guint8 *strings;
		gsize end;

		if (n < 4 || at + n > length || type == 127)
			break;
		strings = f + n;
		for (end = at + n; end + 1 < length && (data[end] != 0 || data[end + 1] != 0); end++)
			;
#define STRING(offset) (n > (offset) ? smbios_string(strings, stop, f[offset]) : NULL)
#define WORD(offset)   (n >= (offset) + 2 ? get16(f + (offset)) : 0)
#define LONG(offset)   (n >= (offset) + 4 ? get32(f + (offset)) : 0)
		if (type == 2 && self->board->model == NULL)
		{
			self->board->maker = STRING(0x04);
			self->board->model = STRING(0x05);
			self->board->version = STRING(0x06);
		}
		else if (type == 3 && n > 5)
			self->board->is_portable = busbar_chassis_is_portable(f[5]);
		else if (type == 4 && self->board->cpu == NULL)
		{
			self->board->cpu = STRING(0x10);
			self->socket = STRING(0x04);
			self->base_mhz = WORD(0x16);
		}
		else if (type == 9 && n > 7)
		{
			gboolean m2 = f[5] >= 0x14 && f[5] <= 0x17;

			if (m2 || (f[5] >= 0x1f && f[5] <= 0x25) || (f[5] >= 0xa5 && f[5] <= 0xc6))
			{
				g_autofree gchar *name = STRING(0x04);
				BusbarSlot *slot = busbar_board_add_slot(self->board, name != NULL ? name : "Slot");

				slot->is_m2 = m2;
				slot->width = smbios_slot_width(f[6]);
				slot->in_use = f[7] == 4;
				/* the bus and function came with SMBIOS 2.6 */
				if (n > 0x10 && f[0x0f] != 0xff && f[0x10] != 0xff)
					slot->root = g_strdup_printf("%04x:%02x:%02x.%x", WORD(0x0d), f[0x0f], f[0x10] >> 3, f[0x10] & 7);
			}
		}
		else if (type == 16)
			self->slots += WORD(0x0d);
		else if (type == 17)
		{
			guint size = WORD(0x0c);
			guint64 bytes;

			if (size == 0xffff)
				size = 0;
			bytes = size == 0x7fff ? (guint64)(LONG(0x1c) & 0x7fffffffU) << 20
			      : (size & 0x8000) != 0 ? (guint64)(size & 0x7fff) << 10 : (guint64)size << 20;
			if (bytes > 0)
			{
				BusbarModule *module = g_new0(BusbarModule, 1);

				module->bytes = bytes;
				module->slot = STRING(0x10);
				module->bank = STRING(0x11);
				module->maker = STRING(0x17);
				module->part = STRING(0x1a);
				module->type = g_strdup(n > 0x12 ? smbios_memory_type(f[0x12]) : NULL);
				module->form = g_strdup(n > 0x0e ? (f[0x0e] == 0x09 ? "DIMM" : f[0x0e] == 0x0d ? "SODIMM"
				                                  : f[0x0e] == 0x11 ? "CAMM" : NULL) : NULL);
				module->rated = WORD(0x15) == 0xffff ? LONG(0x54) : WORD(0x15);
				module->configured = WORD(0x20) == 0xffff ? LONG(0x58) : WORD(0x20);
				module_finish(module);
				g_ptr_array_add(self->modules, module);
			}
		}
#undef STRING
#undef WORD
#undef LONG
		at = end + 2;
	}
	self->board->chipset = busbar_chipset_from_model(self->board->model);
	return self;
}
