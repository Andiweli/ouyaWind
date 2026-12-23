#pragma once

// The legacy combiners (citro3d's TexEnv) written out as a GLSL ES pixel shader: platform/combinershader.hpp's twin, whose
// states and hashes it shares. Everything in lowp: the Tegra 3 does two such sums for one of the longer kind, and their
// range, -2 to 2, holds every step here as long as x 4 goes in two halves
#include "platform/combinershader.hpp"

namespace Combiner
{
inline std::string glslCombine(int func, const std::string& a, const std::string& b, const std::string& c, float scale)
{
	auto sat = [](const std::string& s) { return "clamp(" + s + ", 0.0, 1.0)"; };
	std::string s;
	switch (func)
	{
	case GPU_MODULATE: s = a + " * " + b; break;
	case GPU_ADD: s = sat(a + " + " + b); break;
	case GPU_SUBTRACT: s = sat(a + " - " + b); break;
	case GPU_INTERPOLATE: s = "mix(" + b + ", " + a + ", " + c + ")"; break;
	case GPU_MULTIPLY_ADD: s = sat(a + " * " + b + " + " + c); break;
	default: s = a; break;
	}
	if (scale != 1.0f)
		s = sat("(" + s + ") * 2.0");
	if (scale == 4.0f)
		s = sat(s + " * 2.0");
	return s;
}

inline std::string glslSource(const C3D_TexEnv env[6], bool alphaTest, bool rampFog, CombinerUse& out)
{
	bool tex1Rgb = false;
	auto name = [&](int src, int stage) -> std::string {
		switch (src)
		{
		case GPU_TEXTURE0: out.tex[0] = true; return "t0";
		case GPU_TEXTURE1: out.tex[1] = true; return "t1";
		case GPU_PRIMARY_COLOR: return "vColor";
		case GPU_CONSTANT:
			out.constants = std::max(out.constants, stage + 1);
			return "k[" + std::to_string(stage) + "]";
		default: return "p";
		}
	};
	std::string body;
	for (int i = 0; i < 6; i++)
	{
		const C3D_TexEnv& e = env[i];
		if (i > 0 && passes(e))
			continue;
		std::string rgb[3], al[3];
		for (int a = 0; a < 3; a++)
		{
			if (a < argsOf(e.funcRgb))
			{
				rgb[a] = name(e.srcRgb[a], i) + (e.opRgb[a] == GPU_TEVOP_RGB_SRC_ALPHA ? ".aaa" : e.opRgb[a] == GPU_TEVOP_RGB_SRC_G ? ".ggg" : ".rgb");
				tex1Rgb = tex1Rgb || (e.srcRgb[a] == GPU_TEXTURE1 && e.opRgb[a] != GPU_TEVOP_RGB_SRC_ALPHA);
			}
			if (a < argsOf(e.funcAlpha))
				al[a] = name(e.srcAlpha[a], i) + ".a";
		}
		body += "\tp = vec4(" + glslCombine(e.funcRgb, rgb[0], rgb[1], rgb[2], e.scaleRgb) + ",\n\t\t"
			+ glslCombine(e.funcAlpha, al[0], al[1], al[2], e.scaleAlpha) + ");\n";
	}
	if (alphaTest)
		out.constants = 7;
	const bool sample1 = out.tex[1] && (!rampFog || tex1Rgb);
	std::string s = "precision lowp float;\nvarying mediump vec2 vTexcoord;\nvarying mediump vec2 vFog;\nvarying lowp vec4 vColor;\n";
	if (out.tex[0])
		s += "uniform sampler2D uTexture0;\n";
	if (sample1)
		s += "uniform sampler2D uTexture1;\n";
	if (out.constants)
		s += "uniform vec4 k[7];\n";
	s += "void main()\n{\n\tvec4 p = vec4(0.0);\n";
	if (out.tex[0])
		s += "\tvec4 t0 = texture2D(uTexture0, vTexcoord);\n";
	if (sample1)
		s += "\tvec4 t1 = texture2D(uTexture1, vFog);\n";
	else if (out.tex[1])
		s += "\tvec4 t1 = vec4(0.0, 0.0, 0.0, clamp(vFog.x, 0.0, 1.0));\n";
	s += body;
	if (alphaTest)
		s += "\tif (p.a < k[6].x)\n\t\tdiscard;\n";
	s += "\tgl_FragColor = p;\n}\n";
	out.tex[1] = sample1;
	return s;
}
}
