#pragma once
#include "HeightmapGenAPI.h"
#include <array>
#include <cstddef>
#include <iterator>
#include <string_view>

// Socket counts and parameter slots of every TerrainOp. The preset loader fills
// parameters by name through this table, and TerrainComponent.cpp reads them
// through the same constants. A unit test compares it with TerrainPresetSchema.inc.
namespace terrainComponent {

// Slots in TerrainComponentSettings::parameters.
// clang-format off
namespace param {
namespace clamp { enum { minimum, maximum }; }
namespace power { enum { exponent }; }
namespace smoothstep { enum { low, high }; }
namespace coordinates { enum { z, octave, lacunarity }; }
namespace displace { enum { distortion }; }
namespace perlin3 { enum { octave, lacunarity }; }
namespace ridgeProfile { enum { offset }; }
namespace ridgeOctave { enum { octave, hurst, lacunarity, gain }; }
namespace surface { enum { johansenPrecision }; }
namespace gabor { enum { frequency, second, ratio, kernelDensity }; }
namespace profile { enum { rounding, radialAttenuation }; }
namespace crest { enum { frequency, octaves, frequencyRatio }; }
namespace detail { enum { crestAmplitude, secondAmplitudeRatio }; }
namespace fade { enum { valleyAltitude, peakAltitude }; }
namespace erosionStart {
enum {
	erosionScale, strength, cellScale, creaseRounding, ridgeRounding,
	inputRounding, inputOnset, ridgeInputOnset, assumedSlope, assumedSlopeMix
};
}
namespace phacelle { enum { cellScale, normalization }; }
namespace erosionStep {
enum {
	gullyWeight, detail, creaseRounding, ridgeRounding, gullyOnset,
	ridgeGullyOnset, gain, lacunarity, octaveRounding, count
};
}
// A stack takes every erosionStep parameter, then its own.
namespace erosionStack { enum { cellScale = erosionStep::count, normalization, octaves }; }
namespace erosionEnd { enum { heightOffset, heightOffsetFade }; }
} // namespace param
// clang-format on

// Sockets that carry an erosion::State between the erosion components, in schema order.
enum StateSocket {
	Delta,
	Magnitude,
	SlopeX,
	SlopeY,
	Mask,
	RidgeMask,
	RidgeTarget,
	FadeTarget,
	Strength,
	Frequency,
	Rounding,
	StateSize
};
// Schema name of each state socket.
constexpr auto stateSocketNames = [] {
	std::array<std::string_view, StateSize> names;
	names[Delta] = "delta";
	names[Magnitude] = "magnitude";
	names[SlopeX] = "slope_x";
	names[SlopeY] = "slope_y";
	names[Mask] = "mask";
	names[RidgeMask] = "ridge_mask";
	names[RidgeTarget] = "target";
	names[FadeTarget] = "fade";
	names[Strength] = "strength";
	names[Frequency] = "frequency";
	names[Rounding] = "rounding";
	return names;
}();

struct Parameter {
	const char* name = nullptr;
	int slot = 0;
};

// The erosion stack has the most.
constexpr int maxNamedParameters = 12;

struct Layout {
	TerrainOp operation;
	// Required inputs come first.
	int inputs, outputs, required;
	Parameter parameters[maxNamedParameters]{};
};

constexpr Layout layouts[] = {
	{TerrainOp::Select, 1, 1, 1},
	{TerrainOp::Pack, 2, 2, 2},
	{TerrainOp::Absolute, 1, 1, 1},
	{TerrainOp::Clamp, 1, 1, 1, {{"minimum", param::clamp::minimum}, {"maximum", param::clamp::maximum}}},
	{TerrainOp::Power, 1, 1, 1, {{"exponent", param::power::exponent}}},
	{TerrainOp::Sum, 2, 1, 2},
	{TerrainOp::Product, 2, 1, 2},
	{TerrainOp::Difference, 2, 1, 2},
	{TerrainOp::Smoothstep, 1, 1, 1, {{"low", param::smoothstep::low}, {"high", param::smoothstep::high}}},
	{TerrainOp::Coordinates, 0, 3, 0,
		{{"z", param::coordinates::z}, {"octave", param::coordinates::octave},
			{"lacunarity", param::coordinates::lacunarity}}},
	{TerrainOp::VectorNoise, 3, 3, 3},
	{TerrainOp::Displace, 6, 3, 3, {{"distortion", param::displace::distortion}}},
	{TerrainOp::Perlin3, 3, 1, 3, {{"octave", param::perlin3::octave}, {"lacunarity", param::perlin3::lacunarity}}},
	{TerrainOp::RidgeProfile, 1, 2, 1, {{"offset", param::ridgeProfile::offset}}},
	{TerrainOp::RidgeOctave, 3, 2, 1,
		{{"octave", param::ridgeOctave::octave}, {"hurst", param::ridgeOctave::hurst},
			{"lacunarity", param::ridgeOctave::lacunarity}, {"gain", param::ridgeOctave::gain}}},
	{TerrainOp::Surface, 1, 3, 1, {{"johansen_precision", param::surface::johansenPrecision}}},
	{TerrainOp::Direction, 2, 2, 2},
	{TerrainOp::Gabor, 4, 6, 4,
		{{"frequency", param::gabor::frequency}, {"second", param::gabor::second}, {"ratio", param::gabor::ratio},
			{"kernel_density", param::gabor::kernelDensity}}},
	{TerrainOp::Profile, 6, 5, 6,
		{{"rounding", param::profile::rounding}, {"radial_attenuation", param::profile::radialAttenuation}}},
	{TerrainOp::EnhancedSlope, 5, 2, 5},
	{TerrainOp::Crest, 3, 2, 3,
		{{"frequency", param::crest::frequency}, {"crest_octaves", param::crest::octaves},
			{"frequency_ratio", param::crest::frequencyRatio}}},
	{TerrainOp::Detail, 4, 1, 2,
		{{"crest_amplitude", param::detail::crestAmplitude},
			{"second_amplitude_ratio", param::detail::secondAmplitudeRatio}}},
	{TerrainOp::Compose, 3, 3, 0},
	{TerrainOp::Fade, 1, 1, 1,
		{{"valley_altitude", param::fade::valleyAltitude}, {"peak_altitude", param::fade::peakAltitude}}},
	{TerrainOp::ErosionStart, 3, 11, 3,
		{{"erosion_scale", param::erosionStart::erosionScale}, {"strength", param::erosionStart::strength},
			{"cell_scale", param::erosionStart::cellScale}, {"crease_rounding", param::erosionStart::creaseRounding},
			{"ridge_rounding", param::erosionStart::ridgeRounding},
			{"input_rounding", param::erosionStart::inputRounding}, {"input_onset", param::erosionStart::inputOnset},
			{"ridge_input_onset", param::erosionStart::ridgeInputOnset},
			{"assumed_slope", param::erosionStart::assumedSlope},
			{"assumed_slope_mix", param::erosionStart::assumedSlopeMix}}},
	{TerrainOp::Phacelle, 5, 4, 5,
		{{"cell_scale", param::phacelle::cellScale}, {"normalization", param::phacelle::normalization}}},
	{TerrainOp::ErosionStep, 15, 11, 15,
		{{"gully_weight", param::erosionStep::gullyWeight}, {"detail", param::erosionStep::detail},
			{"crease_rounding", param::erosionStep::creaseRounding},
			{"ridge_rounding", param::erosionStep::ridgeRounding}, {"gully_onset", param::erosionStep::gullyOnset},
			{"ridge_gully_onset", param::erosionStep::ridgeGullyOnset}, {"gain", param::erosionStep::gain},
			{"lacunarity", param::erosionStep::lacunarity}, {"octave_rounding", param::erosionStep::octaveRounding}}},
	{TerrainOp::ErosionStack, 13, 11, 13,
		{{"gully_weight", param::erosionStep::gullyWeight}, {"detail", param::erosionStep::detail},
			{"crease_rounding", param::erosionStep::creaseRounding},
			{"ridge_rounding", param::erosionStep::ridgeRounding}, {"gully_onset", param::erosionStep::gullyOnset},
			{"ridge_gully_onset", param::erosionStep::ridgeGullyOnset}, {"gain", param::erosionStep::gain},
			{"lacunarity", param::erosionStep::lacunarity}, {"octave_rounding", param::erosionStep::octaveRounding},
			{"cell_scale", param::erosionStack::cellScale}, {"normalization", param::erosionStack::normalization},
			{"octaves", param::erosionStack::octaves}}},
	{TerrainOp::ErosionEnd, 5, 3, 5,
		{{"height_offset", param::erosionEnd::heightOffset},
			{"height_offset_fade", param::erosionEnd::heightOffsetFade}}},
	{TerrainOp::Normalize, 2, 3, 2},
};

constexpr bool layoutsFollowTerrainOp() {
	for (size_t i = 0; i < std::size(layouts); ++i)
		if (size_t(layouts[i].operation) != i) return false;
	return std::size(layouts) == size_t(TerrainOp::Normalize) + 1;
}
static_assert(layoutsFollowTerrainOp(), "layouts must list every TerrainOp in order");

constexpr bool layoutsFitComponentSettings() {
	for (const auto& layout : layouts) {
		if (layout.inputs > HG_MAX_COMPONENT_INPUTS) return false;
		for (const auto& parameter : layout.parameters)
			if (parameter.slot < 0 || parameter.slot >= HG_MAX_COMPONENT_PARAMETERS) return false;
	}
	return true;
}
static_assert(layoutsFitComponentSettings(), "TerrainComponentSettings has too few inputs or parameters");

// CommonSettings carries these. Every other schema parameter needs a slot.
constexpr bool isCommonSetting(std::string_view name) {
	return name == "seed" || name == "scale" || name == "amplitude";
}

// Returns -1 when the operation has no such parameter.
constexpr int parameterSlot(const Layout& layout, std::string_view name) {
	for (const auto& parameter : layout.parameters)
		if (parameter.name && name == parameter.name) return parameter.slot;
	return -1;
}

} // namespace terrainComponent
