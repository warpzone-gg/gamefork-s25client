// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "dskFrontEndPage.h"
#include "frontend/SaveCatalog.h"
#include "ogl/glArchivItem_Bitmap_Direct.h"
#include "warpzone/Accounts.h"
#include "gameTypes/ServerType.h"
#include <boost/filesystem/path.hpp>

/// Metadata save browser; hosting/loading remains in GameClient and the existing lobby.
class dskFrontEndLoad final : public dskFrontEndPage
{
public:
    /// A Home Continue target is selected by identity, never by a row position.
    explicit dskFrontEndLoad(const boost::filesystem::path& preferred = {}, ServerType type = ServerType::Local);

    enum ControlIds
    {
        ID_Saves = ID_FIRST_FREE,
        ID_Load,
        ID_Refresh,
        ID_Status,
        ID_Map,
        ID_Date,
        ID_GameTime,
        ID_Players,
        ID_Names,
        ID_Preview,
        ID_Coop,
    };

    void setActive(bool activate = true) override;
    Window* GetPadEntryCtrl(unsigned slot) override;
    bool msgKeyDown(const KeyEvent& ke) override;
    void msgTableSelectItem(unsigned ctrl_id, const std::optional<unsigned>& selection) override;
    void msgTableChooseItem(unsigned ctrl_id, unsigned selection) override;
    void msgPaintBefore() override;
    const frontend::SaveCatalog& GetCatalog() const { return catalog_; }
    boost::filesystem::path GetSelectedPath() const;
    bool HasPreview() const { return static_cast<bool>(preview_); }
    const Rect& GetPreviewArea() const { return previewArea_; }

protected:
    void OnLayout() override;
    void OnChoose(unsigned ctrl_id) override;
    void drawImpl() override;

private:
    ServerType type_;
    void refresh(const boost::filesystem::path& preferred);
    void UpdateDetails();
    void LoadSelected();
    /// A save of the Warpzone account that is not on this machine: its row's path is "cloud:<name>".
    const warpzone::accounts::CloudSave* SelectedCloudSave() const;
    void FinishDownload();
    frontend::SaveCatalog catalog_;
    std::vector<warpzone::accounts::CloudSave> cloud_;
    bool cloudPending_ = false; // the account's list was busy: asked again every frame
    bool downloading_ = false;
    warpzone::accounts::CloudSave downloadingSave_; // the one being downloaded (the selection may move)
    boost::filesystem::path resumeOnce_;
    std::unique_ptr<glArchivItem_Bitmap_Direct> preview_;
    Rect previewArea_;
};
