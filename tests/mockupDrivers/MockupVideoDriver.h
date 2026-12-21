// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "driver/VideoDriver.h"
#include <map>

class MockupVideoDriver : public VideoDriver
{
public:
    MockupVideoDriver(VideoDriverLoaderInterface* CallBack);
    ~MockupVideoDriver() override;
    const char* getName() const override;
    bool initialize() override;
    bool createScreen(const std::string& title, VideoMode newSize, DisplayMode displayMode) override;
    bool resizeScreen(VideoMode newSize, DisplayMode displayMode) override;
    void destroyScreen() override {}
    bool swapBuffers() override { return true; }
    bool messageLoop() override;
    unsigned long getTickCount() const override;
    OpenGL_Loader_Proc getLoaderFunction() const override;
    std::vector<VideoMode> listVideoModes() const override;
    void setMousePos(Position pos) override;
    KeyEvent getModKeyState() const override;
    void* getMapPointer() const override;
    bool isOpenGL() const override { return false; }
    void showErrorMessage(const std::string& title, const std::string& message) override;
    using VideoDriver::findClosestVideoMode;
    using VideoDriver::setNewSize;
    bool isTouchEvent() const override;

    /// Genau die Naht, an der der echte Treiber seine SDL-Ereignisse herausreicht
    /// (IVideoDriver::FetchPadEvents). Ein Test fuellt padEvents_ und der Produktivcode holt sie
    /// mit demselben Aufruf ab wie vom SDL2-Treiber - ohne SDL, ohne DLL, ohne Hardware.
    void FetchPadEvents(std::vector<PadEvent>& out) override
    {
        out = padEvents_;
        padEvents_.clear();
    }
    /// Was der echte Treiber aus SDL geholt haette
    std::vector<PadEvent> padEvents_;

    /// Keys held for GetCharKeyState; a character not listed answers -1 ("cannot tell").
    int GetCharKeyState(char32_t c) const override
    {
        const auto it = keyStates_.find(c);
        return it == keyStates_.end() ? -1 : it->second;
    }
    std::map<char32_t, int> keyStates_;

    KeyEvent modKeyState_;
    unsigned long tickCount_;
    unsigned numTfinger_;
    std::vector<VideoMode> video_modes_;
    bool rejectResize_ = false;
};
