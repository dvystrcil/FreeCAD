// SPDX-License-Identifier: LGPL-2.1-or-later

#include <gtest/gtest.h>
#include "src/App/InitApplication.h"

#include <fmt/format.h>

#include <QDir>
#include <QFile>
#include <QTemporaryFile>

#include <App/Application.h>
#include <Mod/Start/App/RecentFilesModel.h>

using namespace Start;

namespace
{
// Both preference groups RecentFilesModel touches are shared with production code (the
// classic File menu reads/writes BaseApp/Preferences/RecentFiles too, and this is the real
// preference file — tests::initApplication() runs the same App::Application::init() the real
// GUI does). Snapshot on construction, wipe to a clean slate, restore exactly on destruction —
// a test run must never alter or depend on whatever the user's real recent/pinned files are.
class ScopedParamSnapshot
{
public:
    ScopedParamSnapshot(Base::Reference<ParameterGrp> group, std::string countKey)
        : _group(std::move(group))
        , _countKey(std::move(countKey))
        , _savedCount(_group->GetInt(_countKey.c_str(), 0))
    {
        for (long i = 0; i < _savedCount; ++i) {
            auto mruKey = fmt::format("MRU{}", i);
            auto mruValue = _group->GetASCII(mruKey.c_str(), "");
            if (!mruValue.empty()) {
                _savedMRU.emplace_back(mruKey, mruValue);
            }
            auto pinnedKey = fmt::format("Pinned{}", i);
            auto pinnedValue = _group->GetASCII(pinnedKey.c_str(), "");
            if (!pinnedValue.empty()) {
                _savedPinned.emplace_back(pinnedKey, pinnedValue);
            }
            _group->RemoveASCII(mruKey.c_str());
            _group->RemoveASCII(pinnedKey.c_str());
        }
        _group->SetInt(_countKey.c_str(), 0);
    }

    ~ScopedParamSnapshot()
    {
        auto currentCount = _group->GetInt(_countKey.c_str(), 0);
        for (long i = 0; i < currentCount; ++i) {
            _group->RemoveASCII(fmt::format("MRU{}", i).c_str());
            _group->RemoveASCII(fmt::format("Pinned{}", i).c_str());
        }
        for (const auto& [key, value] : _savedMRU) {
            _group->SetASCII(key.c_str(), value);
        }
        for (const auto& [key, value] : _savedPinned) {
            _group->SetASCII(key.c_str(), value);
        }
        _group->SetInt(_countKey.c_str(), _savedCount);
    }

    ScopedParamSnapshot(const ScopedParamSnapshot&) = delete;
    ScopedParamSnapshot(ScopedParamSnapshot&&) = delete;
    ScopedParamSnapshot& operator=(const ScopedParamSnapshot&) = delete;
    ScopedParamSnapshot& operator=(ScopedParamSnapshot&&) = delete;

private:
    Base::Reference<ParameterGrp> _group;
    std::string _countKey;
    long _savedCount;
    std::vector<std::pair<std::string, std::string>> _savedMRU;
    std::vector<std::pair<std::string, std::string>> _savedPinned;
};
}  // namespace

class RecentFilesModelTest: public ::testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        tests::initApplication();
    }

    void SetUp() override
    {
        auto recentFilesGrp = App::GetApplication().GetParameterGroupByPath(
            "User parameter:BaseApp/Preferences/RecentFiles"
        );
        auto startGrp = App::GetApplication().GetParameterGroupByPath(
            "User parameter:BaseApp/Preferences/Mod/Start"
        );
        // Construction order matters for cleanup safety, not for this test's logic — both wipe
        // to empty regardless.
        _recentFilesSnapshot =
            std::make_unique<ScopedParamSnapshot>(recentFilesGrp, "RecentFiles");
        _startSnapshot = std::make_unique<ScopedParamSnapshot>(startGrp, "PinnedFiles");

        // A real, readable file — DisplayedFilesModel::addFile() silently rejects anything
        // that doesn't pass QFileInfo::isReadable().
        _tempFile = std::make_unique<QTemporaryFile>(
            QDir::temp().filePath(QStringLiteral("recent-files-model-test-XXXXXX.FCStd"))
        );
        ASSERT_TRUE(_tempFile->open());
        _tempFile->write("not a real FCStd file, just needs to exist and be readable");
        _tempFile->close();
    }

    void TearDown() override
    {
        _startSnapshot.reset();
        _recentFilesSnapshot.reset();
        _tempFile.reset();
    }

    QString tempFilePath() const
    {
        return _tempFile->fileName();
    }

    /// Writes the temp file into MRU0, as if it were genuinely the most-recently-opened file
    /// via the classic File menu's shared mechanism (RecentFilesAction::appendFile()).
    void seedMRU() const
    {
        auto recentFilesGrp = App::GetApplication().GetParameterGroupByPath(
            "User parameter:BaseApp/Preferences/RecentFiles"
        );
        recentFilesGrp->SetASCII("MRU0", tempFilePath().toStdString());
        recentFilesGrp->SetInt("RecentFiles", 1);
    }

private:
    std::unique_ptr<ScopedParamSnapshot> _recentFilesSnapshot;
    std::unique_ptr<ScopedParamSnapshot> _startSnapshot;
    std::unique_ptr<QTemporaryFile> _tempFile;
};

TEST_F(RecentFilesModelTest, NewFileStartsUnpinned)
{
    RecentFilesModel model;
    model.addFile(tempFilePath());

    ASSERT_EQ(model.rowCount(), 1);
    EXPECT_FALSE(model.data(model.index(0, 0), static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool());
}

TEST_F(RecentFilesModelTest, SetDataPinsAFile)
{
    RecentFilesModel model;
    model.addFile(tempFilePath());

    const QModelIndex idx = model.index(0, 0);
    const bool result =
        model.setData(idx, true, static_cast<int>(DisplayedFilesModelRoles::isPinned));

    EXPECT_TRUE(result);
    EXPECT_TRUE(model.data(idx, static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool());
}

TEST_F(RecentFilesModelTest, SetDataRejectsOtherRoles)
{
    RecentFilesModel model;
    model.addFile(tempFilePath());

    const QModelIndex idx = model.index(0, 0);
    const bool result =
        model.setData(idx, QStringLiteral("nope"), static_cast<int>(DisplayedFilesModelRoles::baseName));

    EXPECT_FALSE(result);
}

TEST_F(RecentFilesModelTest, PinPersistsAcrossReload)
{
    seedMRU();
    RecentFilesModel model;
    model.loadRecentFiles();
    model.setData(model.index(0, 0), true, static_cast<int>(DisplayedFilesModelRoles::isPinned));

    // This is the exact reload path recentFileAdded() triggers on every subsequent file open —
    // the one that used to silently wipe pin state before it was persisted.
    model.loadRecentFiles();

    ASSERT_EQ(model.rowCount(), 1);
    EXPECT_TRUE(model.data(model.index(0, 0), static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool());
}

TEST_F(RecentFilesModelTest, UnpinRemovesFromPersistedList)
{
    seedMRU();
    RecentFilesModel model;
    model.loadRecentFiles();
    const QModelIndex idx = model.index(0, 0);
    model.setData(idx, true, static_cast<int>(DisplayedFilesModelRoles::isPinned));
    model.setData(idx, false, static_cast<int>(DisplayedFilesModelRoles::isPinned));

    // A fresh model instance only knows what's in preferences — proves the unpin actually
    // wrote through, not just updated the in-memory row.
    RecentFilesModel reloaded;
    reloaded.loadRecentFiles();

    ASSERT_EQ(reloaded.rowCount(), 1);
    EXPECT_FALSE(
        reloaded.data(reloaded.index(0, 0), static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool()
    );
}

TEST_F(RecentFilesModelTest, PinnedFileSurvivesEvictionFromMRU)
{
    // The actual point of this feature: a pinned file must still show up even after it's aged
    // out of the shared MRU0..MRUn window entirely (e.g. because many other files were opened
    // via the classic File menu, which shares that same preference group).
    seedMRU();
    RecentFilesModel model;
    model.loadRecentFiles();
    ASSERT_EQ(model.rowCount(), 1) << "seedMRU() didn't produce a loadable row — test setup bug";
    model.setData(model.index(0, 0), true, static_cast<int>(DisplayedFilesModelRoles::isPinned));

    // Simulate full eviction from MRU: the file is no longer in RecentFiles at all, as if
    // enough other files had been opened elsewhere to push it out.
    auto recentFilesGrp = App::GetApplication().GetParameterGroupByPath(
        "User parameter:BaseApp/Preferences/RecentFiles"
    );
    recentFilesGrp->RemoveASCII("MRU0");
    recentFilesGrp->SetInt("RecentFiles", 0);

    model.loadRecentFiles();

    ASSERT_EQ(model.rowCount(), 1)
        << "pinned file disappeared once it aged out of the shared MRU list";
    EXPECT_EQ(
        model.data(model.index(0, 0), static_cast<int>(DisplayedFilesModelRoles::path)).toString(),
        tempFilePath()
    );
    EXPECT_TRUE(model.data(model.index(0, 0), static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool());
}

TEST_F(RecentFilesModelTest, DeletedPinnedFileDoesNotMisattributePinStateToAnotherRow)
{
    // loadRecentFiles() re-applies pin state after building the row list. If that re-apply
    // assumes pinnedPaths[i] always lands at model row i, a pinned file that fails addFile()'s
    // readability check (e.g. deleted from disk since being pinned) shifts every subsequent
    // index — silently marking the WRONG file as pinned instead of just dropping the missing
    // one.
    QTemporaryFile secondPinnedFile(
        QDir::temp().filePath(QStringLiteral("recent-files-model-test-2nd-pinned-XXXXXX.FCStd"))
    );
    ASSERT_TRUE(secondPinnedFile.open());
    secondPinnedFile.write("also not a real FCStd file");
    const QString secondPinnedPath = secondPinnedFile.fileName();
    secondPinnedFile.close();

    QTemporaryFile unrelatedMRUFile(
        QDir::temp().filePath(QStringLiteral("recent-files-model-test-unrelated-XXXXXX.FCStd"))
    );
    ASSERT_TRUE(unrelatedMRUFile.open());
    unrelatedMRUFile.write("a normal, never-pinned recent file");
    const QString unrelatedMRUPath = unrelatedMRUFile.fileName();
    unrelatedMRUFile.close();

    // Pin both tempFilePath() and secondPinnedFile; leave unrelatedMRUFile as a plain MRU entry.
    auto startGrp = App::GetApplication().GetParameterGroupByPath(
        "User parameter:BaseApp/Preferences/Mod/Start"
    );
    startGrp->SetASCII("Pinned0", tempFilePath().toStdString());
    startGrp->SetASCII("Pinned1", secondPinnedPath.toStdString());
    startGrp->SetInt("PinnedFiles", 2);

    auto recentFilesGrp = App::GetApplication().GetParameterGroupByPath(
        "User parameter:BaseApp/Preferences/RecentFiles"
    );
    recentFilesGrp->SetASCII("MRU0", unrelatedMRUPath.toStdString());
    recentFilesGrp->SetInt("RecentFiles", 1);

    // The failure condition: secondPinnedFile no longer exists when loadRecentFiles() runs, so
    // addFile() silently rejects it and it never becomes a row.
    ASSERT_TRUE(QFile::remove(secondPinnedPath));

    RecentFilesModel model;
    model.loadRecentFiles();

    ASSERT_EQ(model.rowCount(), 2)
        << "expected exactly tempFilePath() (pinned) + unrelatedMRUPath (not pinned) — "
           "secondPinnedFile should have been silently dropped, not counted";

    bool foundTempFilePinned = false;
    bool foundUnrelatedUnpinned = false;
    for (int row = 0; row < model.rowCount(); ++row) {
        const QModelIndex idx = model.index(row, 0);
        const auto path = model.data(idx, static_cast<int>(DisplayedFilesModelRoles::path)).toString();
        const auto pinned = model.data(idx, static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool();

        if (path == tempFilePath()) {
            EXPECT_TRUE(pinned) << "the pinned file that still exists must still show as pinned";
            foundTempFilePinned = true;
        }
        else if (path == unrelatedMRUPath) {
            EXPECT_FALSE(pinned)
                << "a plain MRU file got incorrectly marked pinned — index misattribution bug";
            foundUnrelatedUnpinned = true;
        }
    }
    EXPECT_TRUE(foundTempFilePinned);
    EXPECT_TRUE(foundUnrelatedUnpinned);
}

TEST_F(RecentFilesModelTest, PinnedFilesIncreaseTotalCountRatherThanReplacingMRUEntries)
{
    // The original design goal, stated plainly: pinning should grow the total shown, not just
    // protect one slot at the expense of another. This is the additive case — MRU isn't full or
    // evicted, it's untouched; pinned files must show up ON TOP of it.
    std::vector<std::unique_ptr<QTemporaryFile>> mruFiles;
    QStringList mruPaths;
    for (int i = 0; i < 3; ++i) {
        auto file = std::make_unique<QTemporaryFile>(
            QDir::temp().filePath(QStringLiteral("recent-files-model-test-mru-XXXXXX.FCStd"))
        );
        ASSERT_TRUE(file->open());
        file->write("plain recent file, never pinned");
        mruPaths.append(file->fileName());
        file->close();
        mruFiles.push_back(std::move(file));
    }

    QTemporaryFile secondPinnedFile(
        QDir::temp().filePath(QStringLiteral("recent-files-model-test-pinned2-XXXXXX.FCStd"))
    );
    ASSERT_TRUE(secondPinnedFile.open());
    secondPinnedFile.write("second pinned file, distinct from MRU");
    const QString secondPinnedPath = secondPinnedFile.fileName();
    secondPinnedFile.close();

    auto startGrp = App::GetApplication().GetParameterGroupByPath(
        "User parameter:BaseApp/Preferences/Mod/Start"
    );
    startGrp->SetASCII("Pinned0", tempFilePath().toStdString());
    startGrp->SetASCII("Pinned1", secondPinnedPath.toStdString());
    startGrp->SetInt("PinnedFiles", 2);

    auto recentFilesGrp = App::GetApplication().GetParameterGroupByPath(
        "User parameter:BaseApp/Preferences/RecentFiles"
    );
    for (int i = 0; i < mruPaths.size(); ++i) {
        recentFilesGrp->SetASCII(fmt::format("MRU{}", i).c_str(), mruPaths.at(i).toStdString());
    }
    recentFilesGrp->SetInt("RecentFiles", static_cast<int>(mruPaths.size()));

    RecentFilesModel model;
    model.loadRecentFiles();

    // 3 plain MRU entries + 2 pinned entries that don't overlap with MRU at all.
    EXPECT_EQ(model.rowCount(), 5);

    int pinnedCount = 0;
    for (int row = 0; row < model.rowCount(); ++row) {
        if (model.data(model.index(row, 0), static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool()) {
            ++pinnedCount;
        }
    }
    EXPECT_EQ(pinnedCount, 2);
}

TEST_F(RecentFilesModelTest, SetDataOnInvalidIndexDoesNotCrash)
{
    RecentFilesModel model;
    model.addFile(tempFilePath());

    const QModelIndex invalidIndex;
    EXPECT_FALSE(model.setData(invalidIndex, true, static_cast<int>(DisplayedFilesModelRoles::isPinned)));

    const QModelIndex outOfRangeIndex = model.index(5, 0);
    EXPECT_FALSE(
        model.setData(outOfRangeIndex, true, static_cast<int>(DisplayedFilesModelRoles::isPinned))
    );
}
