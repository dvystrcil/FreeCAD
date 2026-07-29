// SPDX-License-Identifier: LGPL-2.1-or-later
/****************************************************************************
 *                                                                          *
 *   Copyright (c) 2024 The FreeCAD Project Association AISBL               *
 *                                                                          *
 *   This file is part of FreeCAD.                                          *
 *                                                                          *
 *   FreeCAD is free software: you can redistribute it and/or modify it     *
 *   under the terms of the GNU Lesser General Public License as            *
 *   published by the Free Software Foundation, either version 2.1 of the   *
 *   License, or (at your option) any later version.                        *
 *                                                                          *
 *   FreeCAD is distributed in the hope that it will be useful, but         *
 *   WITHOUT ANY WARRANTY; without even the implied warranty of             *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU       *
 *   Lesser General Public License for more details.                        *
 *                                                                          *
 *   You should have received a copy of the GNU Lesser General Public       *
 *   License along with FreeCAD. If not, see                                *
 *   <https://www.gnu.org/licenses/>.                                       *
 *                                                                          *
 ***************************************************************************/

#pragma once

#include <QAbstractListModel>
#include <QStringList>
#include <Base/Parameter.h>

#include "DisplayedFilesModel.h"
#include "../StartGlobal.h"

namespace Start
{

/// A model for displaying a list of files including a thumbnail or icon, plus various file
/// statistics.
class StartExport RecentFilesModel: public DisplayedFilesModel
{
    Q_OBJECT
public:
    explicit RecentFilesModel(QObject* parent = nullptr);

    void loadRecentFiles();
    void recentFileAdded(const QString& filename);

    /// Persists DisplayedFilesModelRoles::isPinned to
    /// BaseApp/Preferences/Mod/Start/Pinned* on top of the base class's in-memory update, so a
    /// pin survives both a restart and the next loadRecentFiles() refresh (which otherwise
    /// clears and rebuilds the whole model from the MRU list alone).
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;

private:
    /// Pinned paths, independent of whatever's currently in the shared MRU list — this is what
    /// lets a pinned file keep showing here even after it's aged out of MRU0..MRUn via other
    /// files being opened elsewhere (e.g. the classic File menu shares that same MRU list).
    QStringList loadPinnedPaths() const;
    void savePinnedPaths(const QStringList& paths) const;

    Base::Reference<ParameterGrp> _parameterGroup;
    /// Suppresses the preference write-back in setData() while loadRecentFiles() is
    /// re-applying already-persisted pin state — that's a load, not a user edit.
    bool _loadingPinned = false;
};

}  // namespace Start
