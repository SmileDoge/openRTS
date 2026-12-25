#include "desks.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <system_error>

#include "ui_text.hpp"
#include "viewer_state.hpp"

namespace openrts::viewer {

Desks::Desks() : file_(user_data_directory() / "control_desks.json5") {
    std::ifstream in(file_, std::ios::binary);
    if (in) {
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        std::string error;
        if (!controls_.load(text, known_, error)) {
            // Kept beside: an assignment made now does not write over it.
            problem_ = trf("control_desks.json5 is not read: %s", error.c_str());
            std::cerr << problem_ << std::endl;
            std::error_code ignored;
            auto aside = file_;
            aside += ".bad";
            std::filesystem::copy_file(file_, aside, std::filesystem::copy_options::overwrite_existing, ignored);
        }
    }
    // OPENRTS_TEST_DESK_WINDOW=<a control's name> (automated runs): the window open on it.
    if (const char* test = std::getenv("OPENRTS_TEST_DESK_WINDOW")) {
        open_ = true;
        selected_ = test;
    }
}

Desks::~Desks() = default;

void Desks::save() {
    if (remembered_frozen()) return;
    if (source_ && !script_) known_ = known_desks(*source_);
    const auto fresh = std::filesystem::path(file_).concat(".new");
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out << controls_.save(known_);
        if (!out.flush()) {
            problem_ = tr("control_desks.json5 is not written");
            return;
        }
    }
    std::error_code error;
    std::filesystem::rename(fresh, file_, error);
    if (error) problem_ = tr("control_desks.json5 is not written");
}

void Desks::changed() {
    controls_.changed();
    save();
}

void Desks::read(const double dt, const bool in_cab) {
    if (!active()) {
        if (source_) { // the last assignment taken off, the window shut
            source_.reset();
            script_ = nullptr;
            controls_.devices({});
        }
        return;
    }
    if (!source_) {
        if (const char* test = std::getenv("OPENRTS_TEST_DESK")) {
            std::string error;
            auto script = ScriptedDesks::load(std::filesystem::path(test), error);
            if (!script) {
                std::cerr << "test: no control desk: " << error << std::endl;
                script = std::make_unique<ScriptedDesks>();
            }
            script_ = script.get();
            source_ = std::move(script);
        } else {
            source_ = system_desks(known_);
        }
    }
    if (script_) {
        if (in_cab) script_time_ += dt;
        script_->set_time(script_time_);
    }
    if (source_->read(devices_)) controls_.devices(devices_);
}

} // namespace openrts::viewer
