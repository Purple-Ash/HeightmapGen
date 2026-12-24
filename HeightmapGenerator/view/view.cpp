#include <algorithm>
#include <vector>
#include <cstdint>
#include <chrono>

#include <winx.h>
#include <glad/glad.h>

#include "../library/api/HeightmapGenAPI.h"

struct Sampler {
	Generator generator;
	const char* name;
};

void write_image_data(void* data, int w, int h, Sampler& sampler) {
	uint8_t* pixels = static_cast<uint8_t*>(data);

	printf("Generating image for sampler: '%s'\n", sampler.name);
	std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
	CommonSettings commonSettings{};
	getCommonSettings(sampler.generator, &commonSettings);
	const int stride = std::max(commonSettings.resolution - 1, 1);
	const int lastChunkX = (w - 1) / stride;
	const int lastChunkY = (h - 1) / stride;
	for (int chunkY = 0; chunkY <= lastChunkY; chunkY++) {
		for (int chunkX = 0; chunkX <= lastChunkX; chunkX++) {
			requestChunk(sampler.generator, chunkX, chunkY);
		}
	}

	for (int y = 0; y < h; y ++) {
		for (int x = 0; x < w; x ++) {
			float sample = std::clamp(getPoint(sampler.generator, x, y), 0.0f, 1.0f);

			const uint8_t normalized = static_cast<uint8_t>(255 * sample);

			pixels[0] = normalized;
			pixels[1] = normalized;
			pixels[2] = normalized;

			pixels += 3;
		}
	}

	std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now();
	printf("Done generating, took %dms\n", (int) std::chrono::duration_cast<std::chrono::milliseconds>(end - begin).count());

}

static bool should_run = true;
static int index = 0;
static Context ctx = createContext(-1);

using GeneratorFactory = Generator (*)(Context, CommonSettings);

Generator createSimple(GeneratorFactory factory, float scale, float amplitude) {
	CommonSettings settings {};
	settings.seed = 42;
	settings.scale = scale;
	settings.amplitude = amplitude;
	settings.resolution = 200;
	settings.cacheable = false;

	return factory(ctx, settings);
}

Generator createHydraulicErosion(float scale, float amplitude, Generator generator) {
	CommonSettings settings {};
	settings.seed = 42;
	settings.scale = scale;
	settings.amplitude = amplitude;
	settings.resolution = 200;
	settings.cacheable = true;

	HydraulicErosionSettings hes {};
	hes.seed = settings.seed; // why does HEG has two seeds?
	hes.baseGeneratorImpl = generator;

	return createHydraulicErosionGenerator(ctx, settings, hes);
}

Generator createBlender(float scale, float amplitude, Generator baseGenerator) {
	CommonSettings settings {};
	settings.seed = 42;
	settings.scale = scale;
	settings.amplitude = amplitude;
	settings.resolution = 200;
	settings.cacheable = true;

	BlenderSettings blenderSettings {};
	blenderSettings.baseGeneratorImpl = baseGenerator;
	return createBlenderGenerator(ctx, settings, blenderSettings);
}

Generator createBPGenerator(float amplitude, const char* modelPath) {
	GeneratorRequirements requirements{};
	if (!queryModelRequirements(ctx, modelPath, &requirements)) {
		printf("Failed to query model requirements for BPGenerator with model path: %s\n", modelPath);
		return nullptr;
	}

	CommonSettings settings {};
	settings.seed = 8;
	settings.scale = 1.0f;
	settings.amplitude = amplitude;
	settings.resolution = requirements.resolution;
	settings.cacheable = true;
	Generator gen = createBPGenerator(ctx, settings, BPGeneratorSettings{ modelPath });
	if (!gen) {
		printf("Failed to create BPGenerator with model path: %s\n", modelPath);
	}
	return gen;
}

Generator createModelErosion(float amplitude, ModelErosionSettings modelErosionSettings) {
	GeneratorRequirements requirements{};
	if (!queryModelRequirements(ctx, modelErosionSettings.modelPath, &requirements)) {
		printf("Failed to query model requirements for BPGenerator with model path: %s\n", modelErosionSettings.modelPath);
		return nullptr;
	}

	CommonSettings settings{};
	settings.seed = 42;
	settings.scale = 1.0f;
	settings.amplitude = amplitude;
	settings.resolution = requirements.resolution;
	settings.cacheable = true;

	Generator generator = createModelErosionGenerator(ctx, settings, modelErosionSettings);
	if (!generator) {
		printf("Failed to create ModelErosionGenerator with model path: %s\n", modelErosionSettings.modelPath);
	}
	return generator;
}

static std::vector<Sampler> samplers = {
	{createSimple(createWhiteNoiseGenerator, 1, 1), "White Noise Generator"},
	{createSimple(createCoordinateGenerator, 0.5, 0.001), "Coordinate Generator"},
	{createSimple(createVoronoiGenerator, 0.03, 1), "Voronoi Generator"},
	{createSimple(createPerlinGenerator, 0.05, 1), "Perlin Generator"},
	{createSimple(createBrownianPerlinGenerator, 0.01, 1), "Brownian Perlin Generator"},
	{createBPGenerator(1, "best_step6126.onnx"), "BP Generator (best_step6126.onnx)"},
	{createModelErosion(1, {
		.baseGeneratorImpl = createSimple(createBrownianPerlinGenerator, 0.01, 1),
		.modelPath = "erosion_model.onnx"
	}), "Model Erosion Generator"},
	{createHydraulicErosion(0.01, 1, createSimple(createBrownianPerlinGenerator, 0.01, 1)), "Hydraulic Erosion Generator"},
	{createBlender(0.01f, 1, createHydraulicErosion(0.01, 1, createSimple(createBrownianPerlinGenerator, 0.01, 1))), "Hydraulic Erosion Generator with Blender"},
};

void window_close_handler() {
	should_run = false;
}

void window_keyboard_handler(int state, int keycode) {
	if (keycode == WXK_ENTER && state == WINX_RELEASED) {
		index = (index + 1) % samplers.size();
	}
}

int main(int argc, char *argv[]) {
	const int w = 800;
	const int h = 800;

	void* pixels = malloc(3 * w * h);

	winxHint(WINX_HINT_OPENGL_MAJOR, 4);
	winxHint(WINX_HINT_OPENGL_MINOR, 5);
	if (!winxOpen(w, h, "Noise Viewer")) {
		printf("Failed to open window: %s\n", winxGetError());
		return 1;
	}
	winxSetCloseEventHandler(window_close_handler);
	winxSetKeyboardEventHandler(window_keyboard_handler);

	gladLoadGL();

	int current = -1;

	GLuint texture = 0;
	glCreateTextures(GL_TEXTURE_2D, 1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);

	glTextureParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTextureParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

	GLuint read_fb;
	glGenFramebuffers(1, &read_fb);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, read_fb);
	glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);

	for (int i = 0; i < samplers.size(); i++) {
		if (!samplers[i].generator) {
			samplers.erase(samplers.begin() + i);
			i--;
		}
	}

	while (should_run) {
		winxPollEvents();

		if (current != index) {
			current = index;

			write_image_data(pixels, w, h, samplers[index]);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB,  GL_UNSIGNED_BYTE, pixels);

			winxSetTitle(samplers[index].name);
		}

		glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		winxSwapBuffers();
	}

	winxClose();
	return 0;
}
