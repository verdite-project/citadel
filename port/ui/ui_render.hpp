// RmlUi's drawing, recorded (port/ui/ui_frame.hpp): its geometry and textures kept here, each picture's draws
// written into a ui::Frame for the window to draw (overlay.cpp). Only what the overlays' style sheets use: triangles,
// the font's textures, images an ImageSource gives (the key pictures) and scissor clipping. Transforms, clip masks,
// layers, filters, shaders and other images are not drawn (RmlUi then draws the element without them); the first use
// of each is logged once. Holyland's, less its alpha masks.
#pragma once

#include <RmlUi/Core/RenderInterface.h>

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "ui_frame.hpp"

namespace ui {

// Images a Recorder's owner gives it (the overlays: the key pictures, key_glyphs.hpp), as Holyland's
class ImageSource {
  public:
    virtual ~ImageSource() = default;
    // Whether `source` names one of this source's images
    virtual bool has(const std::string &source) const = 0;
    // The image `source` names, premultiplied RGBA (the id is the Recorder's to set); nullopt when it does not load
    virtual std::optional<TextureUpload> load(const std::string &source) const = 0;
};

class Recorder final : public Rml::RenderInterface {
public:
    // Starts a picture of width x height pixels: the last frame's draws, uploads and releases (handed to the
    // window) are emptied. Textures RmlUi makes or lets go of from here on are this frame's, and those it made or
    // let go of between frames (loading a document) are given to it too.
    void begin_frame(int width, int height);
    // Images come from `images` (owned by the caller, outliving the recorder); none by default
    void set_images(const ImageSource *images) { images_ = images; }
    // The frame is done and goes to the window: textures made or let go of from now wait for the next one
    void end_frame();
    const Frame &frame() const {
        return frame_;
    }
    // A texture made by drawing `what`, or more drawn in the one it names, for this frame on: while one is recorded. Its
    // id; ReleaseTexture lets it go.
    TextureId draw_texture(TextureDrawing what);
    // ... to move what was recorded between two pictures (the automap, automap_view.hpp)
    Frame &frame_to_move() {
        return frame_;
    }

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                Rml::Span<const int> indices) override;
    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                        Rml::TextureHandle texture) override;
    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;
    // Images from set_images' source; others are not drawn (0, nothing; logged once)
    Rml::TextureHandle LoadTexture(Rml::Vector2i &dimensions, const Rml::String &source) override;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) override;
    void ReleaseTexture(Rml::TextureHandle texture) override;
    void EnableScissorRegion(bool enable) override;
    void SetScissorRegion(Rml::Rectanglei region) override;
    void SetTransform(const Rml::Matrix4f *transform) override;
    void EnableClipMask(bool enable) override;

private:
    // a new texture's upload into this frame, or the next when between frames; its id
    TextureId add_upload(TextureUpload upload);

    struct Geometry {
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices;
    };
    std::unordered_map<uintptr_t, Geometry> geometries_;
    uintptr_t next_geometry_ = 1;
    TextureId next_texture_ = 1;
    Frame frame_;
    bool recording_ = false;                // between begin_frame and end_frame
    std::vector<TextureUpload> held_uploads_; // made between frames, for the next
    std::vector<TextureId> held_releases_;
    const ImageSource *images_ = nullptr;
    bool clipping_ = false;
    Rect clip_ = {};
};

} // namespace ui
