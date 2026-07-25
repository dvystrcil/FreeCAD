// SPDX-License-Identifier: LGPL-2.1-or-later

#include <fmt/format.h>

#include <QDir>
#include <QSignalSpy>
#include <QStyleOptionViewItem>
#include <QTemporaryFile>
#include <QTest>

#include <App/Application.h>

#include <Mod/Start/App/RecentFilesModel.h>
#include <Mod/Start/Gui/FileCardDelegate.h>
#include <Mod/Start/Gui/FileCardView.h>
#include <src/App/InitApplication.h>

using namespace Start;
using namespace StartGui;

// NOLINTBEGIN(readability-magic-numbers)

namespace
{
// Same rationale as the App-layer RecentFilesModel tests: this exercises the real preference
// system tests::initApplication() sets up, which is the same file the real GUI reads from.
// Snapshot on construction, wipe to empty, restore on destruction.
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

class testStartGui: public QObject
{
    Q_OBJECT

public:
    testStartGui()
    {
        tests::initApplication();
    }

private Q_SLOTS:

    void init()
    {
        auto recentFilesGrp = App::GetApplication().GetParameterGroupByPath(
            "User parameter:BaseApp/Preferences/RecentFiles"
        );
        auto startGrp = App::GetApplication().GetParameterGroupByPath(
            "User parameter:BaseApp/Preferences/Mod/Start"
        );
        _recentFilesSnapshot = std::make_unique<ScopedParamSnapshot>(recentFilesGrp, "RecentFiles");
        _startSnapshot = std::make_unique<ScopedParamSnapshot>(startGrp, "PinnedFiles");

        _tempFile = std::make_unique<QTemporaryFile>(
            QDir::temp().filePath(QStringLiteral("start-gui-test-XXXXXX.FCStd"))
        );
        QVERIFY(_tempFile->open());
        _tempFile->write("not a real FCStd file, just needs to exist and be readable");
        _tempFile->close();
    }

    void cleanup()
    {
        _startSnapshot.reset();
        _recentFilesSnapshot.reset();
        _tempFile.reset();
    }

    void test_ClickingPinIconTogglesWithoutActivatingTheCard()  // NOLINT
    {
        RecentFilesModel model;
        model.addFile(_tempFile->fileName());
        QCOMPARE(model.rowCount(), 1);

        FileCardView view;
        auto* delegate = new FileCardDelegate(&view);  // NOLINT(cppcoreguidelines-owning-memory)
        view.setModel(&model);
        view.setItemDelegate(delegate);
        view.resize(400, 400);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

        const QModelIndex idx = model.index(0, 0);
        const QRect cardRect = view.visualRect(idx);
        QVERIFY(!cardRect.isEmpty());

        QStyleOptionViewItem option;
        option.rect = cardRect;
        const QRect pinRect = delegate->pinIconRect(option);
        QVERIFY(cardRect.contains(pinRect));

        QSignalSpy clickedSpy(&view, &QAbstractItemView::clicked);

        QVERIFY(!model.data(idx, static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool());
        QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, pinRect.center());
        QCOMPARE(clickedSpy.count(), 0);
        QVERIFY(model.data(idx, static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool());

        // Clicking the same spot again un-pins it — and still shouldn't activate the card.
        QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, pinRect.center());
        QCOMPARE(clickedSpy.count(), 0);
        QVERIFY(!model.data(idx, static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool());
    }

    void test_ClickingElsewhereOnTheCardStillActivatesIt()  // NOLINT
    {
        // Control case for the test above: prove mousePressEvent()'s pin-region interception
        // doesn't accidentally swallow normal clicks too.
        RecentFilesModel model;
        model.addFile(_tempFile->fileName());

        FileCardView view;
        auto* delegate = new FileCardDelegate(&view);  // NOLINT(cppcoreguidelines-owning-memory)
        view.setModel(&model);
        view.setItemDelegate(delegate);
        view.resize(400, 400);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

        const QModelIndex idx = model.index(0, 0);
        const QRect cardRect = view.visualRect(idx);
        QSignalSpy clickedSpy(&view, &QAbstractItemView::clicked);

        // Top-left corner of the card is far from the pin icon (bottom-right).
        QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, cardRect.topLeft() + QPoint(2, 2));

        QCOMPARE(clickedSpy.count(), 1);
        QVERIFY(!model.data(idx, static_cast<int>(DisplayedFilesModelRoles::isPinned)).toBool());
    }

private:
    std::unique_ptr<ScopedParamSnapshot> _recentFilesSnapshot;
    std::unique_ptr<ScopedParamSnapshot> _startSnapshot;
    std::unique_ptr<QTemporaryFile> _tempFile;
};

// NOLINTEND(readability-magic-numbers)

QTEST_MAIN(testStartGui)

#include "StartGui.moc"
