#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<uint> input_overdraw : register(t0);

struct PSInput
{
	float4 pos : SV_POSITION;
	float2 uv : TEXCOORD;
};

// Unreal-style quad overdraw heatmap ramp (dark blue -> blue -> cyan -> green -> yellow -> orange -> red -> magenta -> white)
float3 overdraw_ramp(float count)
{
	const float3 c0 = float3(0.008, 0.010, 0.025); // background / no geometry
	const float3 c1 = float3(0.0, 0.12, 0.60);     // low overdraw: blue
	const float3 c2 = float3(0.0, 0.35, 1.0);      // blue
	const float3 c3 = float3(0.0, 0.75, 1.0);      // light blue / cyan
	const float3 c4 = float3(0.12, 1.0, 0.18);     // green
	const float3 c5 = float3(1.0, 0.96, 0.0);      // yellow
	const float3 c6 = float3(1.0, 0.45, 0.0);      // orange
	const float3 c7 = float3(1.0, 0.0, 0.0);       // red
	const float3 c8 = float3(1.0, 0.0, 1.0);       // magenta
	const float3 c9 = float3(1.0, 1.0, 1.0);       // white

	if (count <= 0.0) return c0;
	if (count < 1.0) return lerp(c0, c1, count);
	if (count < 2.0) return lerp(c1, c2, count - 1.0);
	if (count < 3.0) return lerp(c2, c3, count - 2.0);
	if (count < 4.0) return lerp(c3, c4, count - 3.0);
	if (count < 5.0) return lerp(c4, c5, count - 4.0);
	if (count < 6.0) return lerp(c5, c6, count - 5.0);
	if (count < 7.0) return lerp(c6, c7, count - 6.0);
	if (count < 8.0) return lerp(c7, c8, count - 7.0);
	if (count < 9.0) return lerp(c8, c9, count - 8.0);
	return c9;
}

// Tiny 4x6 bitmap glyphs for the legend (digits, '+', and the title letters)
uint glyph_mask(uint c)
{
	switch (c)
	{
		case 48: return 0x699996u; // '0'
		case 49: return 0xE44464u; // '1'
		case 50: return 0xF24896u; // '2'
		case 51: return 0x786887u; // '3'
		case 52: return 0x44F564u; // '4'
		case 53: return 0x78871Fu; // '5'
		case 54: return 0x699716u; // '6'
		case 55: return 0x22448Fu; // '7'
		case 56: return 0x699696u; // '8'
		case 57: return 0x68E996u; // '9'
		case 43: return 0x004E40u; // '+'
		case 81: return 0x869996u; // 'Q'
		case 85: return 0x699999u; // 'U'
		case 65: return 0x99F996u; // 'A'
		case 68: return 0x799997u; // 'D'
		case 79: return 0x699996u; // 'O'
		case 86: return 0x669999u; // 'V'
		case 69: return 0xF1171Fu; // 'E'
		case 82: return 0x995797u; // 'R'
		case 87: return 0x9F9999u; // 'W'
		default: return 0x000000u;
	}
}

float glyph_sample(int2 pixel, int2 pos, uint c, int scale)
{
	const int2 local = pixel - pos;
	if (local.x < 0 || local.y < 0)
		return 0.0;
	if (local.x >= 4 * scale || local.y >= 6 * scale)
		return 0.0;
	const uint2 cell = uint2(local) / uint(scale);
	const uint bit = cell.y * 4u + cell.x;
	return float((glyph_mask(c) >> bit) & 1u);
}

float rounded_box_sdf(float2 p, float2 half_size, float radius)
{
	const float2 q = abs(p) - half_size + radius;
	return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

float4 main(PSInput input) : SV_TARGET
{
	const float2 uv = saturate(input.uv);
	uint tex_width, tex_height;
	input_overdraw.GetDimensions(tex_width, tex_height);
	const uint2 texel = min(uint2(uv * float2(tex_width, tex_height)), uint2(tex_width - 1, tex_height - 1));
	const uint raw = input_overdraw.Load(int3(texel, 0));

	const bool wireframe = (raw & 0x80000000u) != 0u;
	const uint count = raw & 0x7FFFFFFFu;

	float3 color = overdraw_ramp((float)count);

	if (wireframe)
	{
		const float3 wire_color = float3(0.10, 0.55, 1.0);
		color = lerp(color, wire_color, 0.60);
	}

	// Legend overlay (bottom-center):
	// gradient ramp + numeric overdraw count labels, drawn in viewport pixel space.
	const uint2 out_res = postprocess.resolution;
	if (out_res.x > 0 && out_res.y > 0)
	{
		const int ui = max(1, int(floor(float(out_res.y) / 900.0 + 0.5)));
		const int2 res = int2(out_res);
		const int margin = 16 * ui;
		const int panel_w = 380 * ui;
		const int panel_h = 64 * ui;
		const int2 panel_min = int2((res.x - panel_w) / 2, res.y - panel_h - margin);
		const int2 panel_max = panel_min + int2(panel_w, panel_h);
		const int2 pixel = int2(uv * float2(out_res));

		const float2 center = float2(panel_min + panel_max) * 0.5;
		const float2 half_size = float2(panel_w, panel_h) * 0.5;
		const float sd = rounded_box_sdf(float2(pixel) - center, half_size, 6.0 * float(ui));
		const float panel_cover = saturate(0.5 - sd);
		const float panel_inner = saturate(0.5 - (sd + 1.5 * float(ui)));
		const float panel_border = saturate(panel_cover - panel_inner);

		color = lerp(color, float3(0.018, 0.024, 0.042), panel_cover * 0.94);
		color = lerp(color, float3(0.22, 0.34, 0.52), panel_border * 0.92);

		// Gradient bar:
		const int2 bar_min = panel_min + int2(14 * ui, 23 * ui);
		const int2 bar_max = int2(panel_max.x - 14 * ui, bar_min.y + 11 * ui);
		const int bar_w = bar_max.x - bar_min.x;
		const int2 bar_outer_min = bar_min - int2(ui, ui);
		const int2 bar_outer_max = bar_max + int2(ui, ui);
		if (pixel.x >= bar_outer_min.x && pixel.x < bar_outer_max.x && pixel.y >= bar_outer_min.y && pixel.y < bar_outer_max.y)
		{
			if (pixel.x >= bar_min.x && pixel.x < bar_max.x && pixel.y >= bar_min.y && pixel.y < bar_max.y)
			{
				const float t = saturate((float(pixel.x - bar_min.x) + 0.5) / float(bar_w));
				color = overdraw_ramp(t * 9.0);
			}
			else
			{
				color = float3(0.24, 0.35, 0.52);
			}
		}

		const int glyph_scale = 2 * ui;
		const int advance = 5 * glyph_scale;
		// Title: QUAD OVERDRAW
		int title_cov = 0;
		const int2 title_pos = panel_min + int2(14 * ui, 7 * ui);
		title_cov += int(glyph_sample(pixel, title_pos + int2(0 * advance, 0), 81, glyph_scale)); // Q
		title_cov += int(glyph_sample(pixel, title_pos + int2(1 * advance, 0), 85, glyph_scale)); // U
		title_cov += int(glyph_sample(pixel, title_pos + int2(2 * advance, 0), 65, glyph_scale)); // A
		title_cov += int(glyph_sample(pixel, title_pos + int2(3 * advance, 0), 68, glyph_scale)); // D
		title_cov += int(glyph_sample(pixel, title_pos + int2(5 * advance, 0), 79, glyph_scale)); // O
		title_cov += int(glyph_sample(pixel, title_pos + int2(6 * advance, 0), 86, glyph_scale)); // V
		title_cov += int(glyph_sample(pixel, title_pos + int2(7 * advance, 0), 69, glyph_scale)); // E
		title_cov += int(glyph_sample(pixel, title_pos + int2(8 * advance, 0), 82, glyph_scale)); // R
		title_cov += int(glyph_sample(pixel, title_pos + int2(9 * advance, 0), 68, glyph_scale)); // D
		title_cov += int(glyph_sample(pixel, title_pos + int2(10 * advance, 0), 82, glyph_scale)); // R
		title_cov += int(glyph_sample(pixel, title_pos + int2(11 * advance, 0), 65, glyph_scale)); // A
		title_cov += int(glyph_sample(pixel, title_pos + int2(12 * advance, 0), 87, glyph_scale)); // W

		// Ticks and count labels 0..9+
		int label_cov = 0;
		int tick_cov = 0;
		const int label_y = panel_min.y + 40 * ui;
		for (uint i = 0u; i <= 9u; ++i)
		{
			const int tick_x = bar_min.x + int(floor(float(bar_w) * float(i) / 9.0 + 0.5));
			if (pixel.x >= tick_x - ui / 2 && pixel.x < tick_x + max(ui / 2, 1) && pixel.y >= bar_max.y + 2 * ui && pixel.y < bar_max.y + 5 * ui)
			{
				tick_cov = 1;
			}
			if (i < 9u)
			{
				const int start_x = tick_x - 4 * ui;
				label_cov += int(glyph_sample(pixel, int2(start_x, label_y), 48u + i, glyph_scale));
			}
			else
			{
				const int start_x = tick_x - 9 * ui;
				label_cov += int(glyph_sample(pixel, int2(start_x, label_y), 57u, glyph_scale));
				label_cov += int(glyph_sample(pixel, int2(start_x + advance, label_y), 43u, glyph_scale));
			}
		}

		const float text_cover = saturate(float(title_cov + label_cov + tick_cov));
		color = lerp(color, float3(0.78, 0.86, 0.97), text_cover);
	}

	return float4(color, 1.0);
}
