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

#include "RecentFilesModel.h"
#include <App/Application.h>
#include <App/ProjectFile.h>

using namespace Start;

RecentFilesModel::RecentFilesModel(QObject* parent)
    : DisplayedFilesModel(parent)
{
    _parameterGroup = App::GetApplication().GetParameterGroupByPath(
        "User parameter:BaseApp/Preferences/RecentFiles"
    );
}

void RecentFilesModel::loadRecentFiles()
{
    beginResetModel();
    clear();

    const QStringList pinnedPaths = loadPinnedPaths();

    // Pinned files first, and independent of the MRU window below — this is what keeps them
    // visible even after they've aged out of MRU0..MRUn.
    for (const auto& path : pinnedPaths) {
        addFile(path);
    }

    auto numRows {_parameterGroup->GetInt("RecentFiles", 0)};
    for (int i = 0; i < numRows; ++i) {
        auto entry = fmt::format("MRU{}", i);
        auto path = QString::fromStdString(_parameterGroup->GetASCII(entry.c_str(), ""));
        if (!pinnedPaths.contains(path)) {  // don't list a pinned file twice
            addFile(path);
        }
    }
    endResetModel();

    // Re-apply the persisted pin flag now that the rows exist. Looked up by path, not by
    // position — addFile() silently drops anything that fails a readability check (e.g. a
    // pinned file deleted since being pinned), so pinnedPaths[i] is NOT guaranteed to land at
    // model row i. Suppressed from writing back to preferences — this is restoring state, not
    // a user toggling it.
    _loadingPinned = true;
    for (const auto& pinnedPath : pinnedPaths) {
        for (int row = 0; row < rowCount(); ++row) {
            const QModelIndex rowIndex = index(row, 0);
            if (rowIndex.data(static_cast<int>(DisplayedFilesModelRoles::path)).toString() == pinnedPath) {
                setData(rowIndex, true, static_cast<int>(DisplayedFilesModelRoles::isPinned));
                break;
            }
        }
    }
    _loadingPinned = false;
}

void RecentFilesModel::recentFileAdded(const QString& filename)
{
    Q_UNUSED(filename)
    loadRecentFiles();
}

bool RecentFilesModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    const QString path = index.data(static_cast<int>(DisplayedFilesModelRoles::path)).toString();

    if (!DisplayedFilesModel::setData(index, value, role)) {
        return false;
    }

    if (static_cast<DisplayedFilesModelRoles>(role) == DisplayedFilesModelRoles::isPinned
        && !_loadingPinned) {
        QStringList pinned = loadPinnedPaths();
        if (value.toBool()) {
            if (!pinned.contains(path)) {
                pinned.append(path);
            }
        }
        else {
            pinned.removeAll(path);
        }
        savePinnedPaths(pinned);
    }

    return true;
}

QStringList RecentFilesModel::loadPinnedPaths() const
{
    auto startGrp = App::GetApplication().GetParameterGroupByPath(
        "User parameter:BaseApp/Preferences/Mod/Start"
    );
    auto count = startGrp->GetInt("PinnedFiles", 0);
    QStringList paths;
    for (long i = 0; i < count; ++i) {
        auto entry = fmt::format("Pinned{}", i);
        auto path = startGrp->GetASCII(entry.c_str(), "");
        if (!path.empty()) {
            paths.append(QString::fromStdString(path));
        }
    }
    return paths;
}

void RecentFilesModel::savePinnedPaths(const QStringList& paths) const
{
    auto startGrp = App::GetApplication().GetParameterGroupByPath(
        "User parameter:BaseApp/Preferences/Mod/Start"
    );
    auto oldCount = startGrp->GetInt("PinnedFiles", 0);
    for (long i = 0; i < oldCount; ++i) {
        startGrp->RemoveASCII(fmt::format("Pinned{}", i).c_str());
    }
    for (int i = 0; i < paths.size(); ++i) {
        startGrp->SetASCII(fmt::format("Pinned{}", i).c_str(), paths.at(i).toStdString());
    }
    startGrp->SetInt("PinnedFiles", static_cast<long>(paths.size()));
}
