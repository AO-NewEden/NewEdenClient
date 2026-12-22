// SPDX-License-Identifier: GPL-3.0-only
// Writes the client's colour files from OpenColorIO, so that players don't need OpenColorIO.
// Run it through the build's "colour" target after changing the configuration below.
#include <OpenColorIO/OpenColorIO.h>

#include <array>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>

namespace OCIO = OCIO_NAMESPACE;

namespace {

// Pinned, so that the picture only changes when we choose to.
constexpr const char *Configuration = "cg-config-v2.2.0_aces-v1.3_ocio-v2.4";
// What Godot works in when nothing converts it: its colours and pictures are sRGB.
constexpr const char *GodotSpace = "Linear Rec.709 (sRGB)";
// Where the scene is lit.
constexpr const char *WorkingSpace = "ACEScg";
constexpr const char *Display = "sRGB - Display";
constexpr const char *View = "ACES 1.0 - SDR Video";

using Matrix = std::array<std::array<double, 3>, 3>;

const char *const Notice = "Written by tools/colour from OpenColorIO's built-in configuration";

Matrix columns(const OCIO::ConstCPUProcessorRcPtr &processor)
{
    Matrix matrix{};
    for (int column = 0; column < 3; ++column) {
        std::array<float, 3> rgb{};
        rgb[std::size_t(column)] = 1;
        processor->applyRGB(rgb.data());
        for (int row = 0; row < 3; ++row)
            matrix[std::size_t(row)][std::size_t(column)] = rgb[std::size_t(row)];
    }
    return matrix;
}

std::string number(double value)
{
    std::ostringstream text;
    text << std::setprecision(9) << std::fixed << value;
    return text.str();
}

std::string cppMatrix(const char *name, const Matrix &matrix)
{
    std::string text = "inline constexpr std::array<std::array<float, 3>, 3> " + std::string(name)
            + "{{\n";
    for (const auto &row : matrix) {
        text += "        {" + number(row[0]) + "f, " + number(row[1]) + "f, " + number(row[2])
                + "f},\n";
    }
    return text + "}};\n";
}

// Godot's mat3 takes columns.
std::string shaderMatrix(const char *name, const Matrix &matrix)
{
    std::string text = "const mat3 " + std::string(name) + " = mat3(";
    for (int column = 0; column < 3; ++column) {
        text += std::string(column > 0 ? ", " : "") + "vec3(";
        for (int row = 0; row < 3; ++row) {
            text += std::string(row > 0 ? ", " : "")
                    + number(matrix[std::size_t(row)][std::size_t(column)]);
        }
        text += ")";
    }
    return text + ");\n";
}

void write(const std::filesystem::path &path, const std::string &contents)
{
    std::ofstream file(path, std::ios::binary);
    file << contents;
    if (!file)
        throw std::runtime_error("can't write " + path.string());
    std::printf("Wrote %s\n", path.string().c_str());
}

void writeAll(const std::filesystem::path &source)
{
    const OCIO::ConstConfigRcPtr config = OCIO::Config::CreateFromBuiltinConfig(Configuration);
    const Matrix toWorking = columns(
            config->getProcessor(GodotSpace, WorkingSpace)->getDefaultCPUProcessor());
    const Matrix fromWorking = columns(
            config->getProcessor(WorkingSpace, GodotSpace)->getDefaultCPUProcessor());

    write(source / "src/data/working_colour.h",
          "// SPDX-License-Identifier: GPL-3.0-only\n// " + std::string(Notice) + " "
                  + Configuration + ".\n#pragma once\n\n#include <array>\n\nnamespace neweden {\n\n"
                  + "// From linear sRGB colours to " + WorkingSpace
                  + ", where the scene is lit, and back.\n"
                  + cppMatrix("ToWorkingColour", toWorking)
                  + cppMatrix("FromWorkingColour", fromWorking)
                  + "\n} // namespace neweden\n");

    write(source / "game/working_colour.gdshaderinc",
          "// SPDX-License-Identifier: GPL-3.0-only\n// " + std::string(Notice) + " "
                  + Configuration + ".\n// The scene is lit in " + WorkingSpace
                  + ". Colours written as sRGB pass through working() first;\n"
                  + "// textures from the texture cache already are in it.\n"
                  + "#ifndef WORKING_COLOUR\n#define WORKING_COLOUR\n"
                  + shaderMatrix("TO_WORKING", toWorking)
                  + shaderMatrix("FROM_WORKING", fromWorking)
                  + "vec3 working(vec3 linear_srgb) {\n\treturn TO_WORKING * linear_srgb;\n}\n"
                  + "// For shaders that mix what's on the screen with colours written as sRGB.\n"
                  + "vec3 from_working(vec3 colour) {\n\treturn FROM_WORKING * colour;\n}\n"
                  + "#endif\n");

    const OCIO::DisplayViewTransformRcPtr transform = OCIO::DisplayViewTransform::Create();
    transform->setSrc(WorkingSpace);
    transform->setDisplay(Display);
    transform->setView(View);
    const OCIO::ConstGPUProcessorRcPtr gpu =
            config->getProcessor(transform)->getOptimizedGPUProcessor(OCIO::OPTIMIZATION_DEFAULT);
    OCIO::GpuShaderDescRcPtr shader = OCIO::GpuShaderDesc::CreateShaderDesc();
    shader->setLanguage(OCIO::GPU_LANGUAGE_GLSL_4_0);
    shader->setFunctionName("ocioDisplay");
    shader->setResourcePrefix("ocio_");
    gpu->extractGpuShaderInfo(shader);
    if (shader->getNumTextures() != 0 || shader->getNum3DTextures() != 0
        || shader->getNumUniforms() != 0)
        throw std::runtime_error("the display transform needs tables or settings, which the "
                                 "client doesn't pass to it");

    write(source / "src/client/display_transform.h",
          "// SPDX-License-Identifier: GPL-3.0-only\n// " + std::string(Notice) + " "
                  + Configuration + ":\n// " + View + " on " + Display + ", from " + WorkingSpace
                  + ".\n#pragma once\n\nnamespace neweden {\n\n"
                  + "// GLSL that defines vec4 ocioDisplay(vec4), giving display-encoded colour.\n"
                  + "inline constexpr const char *DisplayTransform = R\"glsl(\n"
                  + shader->getShaderText() + ")glsl\";\n\n} // namespace neweden\n");
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "Usage: %s <source folder>\n", argv[0]);
        return 2;
    }
    try {
        writeAll(argv[1]);
    } catch (const std::exception &problem) {
        std::fprintf(stderr, "Colour files not written: %s\n", problem.what());
        return 1;
    }
    return 0;
}
