// The UI: native Avkon (tabs in the navi pane, system list, menu, queries and notes).
// The app UI derives from CAknAppUi, not QS60MainAppUi: that one lets Qt rewrite the softkeys at every focus change.
// Engine slots are always called queued: called directly from an Avkon event, their deleteLater() would never run.
#include <aknapp.h>
#include <akndoc.h>
#include <aknappui.h>
#include <aknlists.h>
#include <akntitle.h>
#include <aknnavi.h>
#include <aknnavide.h>
#include <akntabgrp.h>
#include <akntabobserver.h>
#include <aknquerydialog.h>
#include <aknlistquerydialog.h>
#include <aknpopupheadingpane.h>
#include <aknnotewrappers.h>
#include <AknCommonDialogsDynMem.h>
#include <AknsBasicBackgroundControlContext.h>
#include <AknsDrawUtils.h>
#include <aknsutils.h>
#include <aknsconstants.h>
#include <eikspane.h>
#include <eikmenup.h>
#include <eikclbd.h>
#include <apgtask.h>
#include <txtetext.h>
#include <avkon.hrh>
#include <oqs_ui.rsg>
#include "oqs_ui.hrh"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QImage>
#include <QPainter>
#include <QUrl>
#include "avkonui.h"
#include "engine.h"
#include "applog.h"
#include "paths.h"

static TPtrC ptr(const QString &s) { return TPtrC(reinterpret_cast<const TUint16 *>(s.utf16()), s.length()); }
static QString str(const TDesC &d) { return QString::fromUtf16(d.Ptr(), d.Length()); }

// Tab icons, drawn in the theme's text colour on a 48x48 grid.
static QImage tabIcon(int tab, int side, const QColor &color)
{
    QImage pm(side, side, QImage::Format_ARGB32_Premultiplied);
    pm.fill(0);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(side / 48.0, side / 48.0);
    p.setPen(QPen(color, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    switch (tab) {
    case 0: // arrow into a tray
        p.drawLine(24, 6, 24, 30);
        p.drawPolyline(QPolygon() << QPoint(14, 21) << QPoint(24, 31) << QPoint(34, 21));
        p.drawPolyline(QPolygon() << QPoint(7, 30) << QPoint(7, 41) << QPoint(41, 41) << QPoint(41, 30));
        break;
    case 1: // paper plane
        p.setBrush(color);
        p.drawPolygon(QPolygon() << QPoint(6, 8) << QPoint(43, 24) << QPoint(6, 40) << QPoint(12, 24));
        p.setCompositionMode(QPainter::CompositionMode_Clear);
        p.drawLine(13, 24, 28, 24);
        break;
    case 2: // clock
        p.drawEllipse(QPoint(24, 24), 17, 17);
        p.drawPolyline(QPolygon() << QPoint(24, 14) << QPoint(24, 25) << QPoint(31, 29));
        break;
    default: // gear
        p.setPen(QPen(color, 7, Qt::SolidLine, Qt::FlatCap));
        p.translate(24, 24);
        for (int i = 0; i < 8; ++i) { p.drawLine(0, 13, 0, 20); p.rotate(45); }
        p.setPen(QPen(color, 6));
        p.drawEllipse(QPoint(0, 0), 11, 11);
    }
    p.end();
    return pm;
}

enum Tab { TabIn, TabOut, TabHistory, TabSettings, TabCount };
enum Action { ActNone, ActStatus, ActOpen, ActPick, ActSend, ActRename, ActAutoAccept, ActWifi };

struct Row {
    Row(const QString &t = QString(), const QString &s = QString(), Action a = ActNone, const QVariant &d = QVariant())
        : title(t), sub(s), action(a), data(d) {}
    QString title, sub;
    Action action;
    QVariant data;
};

class MRowObserver {
public:
    virtual void RowChosenL(int index) = 0;
    virtual void StepTabL(int step) = 0;
};

// The one page: the system's two-line list on the theme background. Tabs only change its rows.
class CPage : public CCoeControl, public MEikListBoxObserver
{
public:
    explicit CPage(MRowObserver &o) : observer(o) {}
    ~CPage() { delete list; delete texts; delete background; }
    void ConstructL(const TRect &rect)
    {
        CreateWindowL();
        background = CAknsBasicBackgroundControlContext::NewL(KAknsIIDQsnBgAreaMain, rect, ETrue);
        texts = new (ELeave) CDesCArrayFlat(8);
        list = new (ELeave) CAknDoubleStyleListBox;
        list->SetContainerWindowL(*this);
        list->ConstructL(this, EAknListBoxSelectionList);
        list->SetListBoxObserver(this);
        list->CreateScrollBarFrameL(ETrue);
        list->ScrollBarFrame()->SetScrollBarVisibilityL(CEikScrollBarFrame::EOff, CEikScrollBarFrame::EAuto);
        list->Model()->SetItemTextArray(texts);
        list->Model()->SetOwnershipType(ELbmDoesNotOwnItemArray);
        list->ItemDrawer()->FormattedCellData()->EnableMarqueeL(ETrue); // long names scroll
        SetRect(rect);
        ActivateL();
    }
    void SetRowsL(const QList<Row> &rows, bool toTop)
    {
        const TInt current = toTop ? 0 : Max(0, list->CurrentItemIndex());
        texts->Reset();
        foreach (const Row &r, rows) {
            // tab separates the columns of a list item, so it must not come from a name or text
            const QString line = "\t" + clean(r.title) + "\t" + clean(r.sub);
            texts->AppendL(ptr(line));
        }
        list->HandleItemAdditionL();
        if (texts->Count()) list->SetCurrentItemIndex(Min(current, texts->Count() - 1));
        DrawDeferred();
    }
    TKeyResponse OfferKeyEventL(const TKeyEvent &key, TEventCode type)
    {
        if (type == EEventKey && (key.iCode == EKeyLeftArrow || key.iCode == EKeyRightArrow)) {
            observer.StepTabL(key.iCode == EKeyLeftArrow ? -1 : 1);
            return EKeyWasConsumed;
        }
        return list->OfferKeyEventL(key, type);
    }

private:
    static QString clean(const QString &s) { return s.left(160).simplified(); }
    void HandleListBoxEventL(CEikListBox *, TListBoxEvent event)
    {
        if (event == EEventEnterKeyPressed || event == EEventItemSingleClicked) observer.RowChosenL(list->CurrentItemIndex());
    }
    void SizeChanged()
    {
        if (background) background->SetRect(Rect());
        if (list) list->SetRect(Rect());
    }
    void FocusChanged(TDrawNow now) { if (list) list->SetFocus(IsFocused(), now); }
    TInt CountComponentControls() const { return list ? 1 : 0; }
    CCoeControl *ComponentControl(TInt) const { return list; }
    void Draw(const TRect &rect) const { AknsDrawUtils::Background(AknsUtils::SkinInstance(), background, this, SystemGc(), rect); }
    TTypeUid::Ptr MopSupplyObject(TTypeUid id)
    {
        if (id.iUid == MAknsControlContext::ETypeId && background) return MAknsControlContext::SupplyMopObject(id, background);
        return CCoeControl::MopSupplyObject(id);
    }

    MRowObserver &observer;
    CAknDoubleStyleListBox *list;
    CDesCArrayFlat *texts;
    CAknsBasicBackgroundControlContext *background;
};

// The "Terima?" question, which the app itself must be able to close.
class CQuestion : public CAknQueryDialog
{
public:
    void CloseL() { TryExitL(EAknSoftkeyNo); }
};

class CUi : public CAknAppUi, public MAknTabObserver, public MRowObserver
{
public:
    ~CUi()
    {
        if (page) RemoveFromStack(page);
        delete page;
        delete deco;
    }
    void ConstructL()
    {
        iEikonEnv->DisableExitChecks(ETrue); // Qt keeps static objects, see QS60MainAppUi::ConstructL
        BaseConstructL(EAknEnableSkin | EAknSingleClickCompatible | EAknTouchCompatible);
        page = new (ELeave) CPage(*this);
        page->SetMopParent(this);
        page->ConstructL(ClientRect());
        AddToStackL(page);
    }

    // The engine exists only after QApplication, which creates this object.
    void Attach(Engine *e)
    {
        engine = e;
        if (!e) return;
        TRAPD(err, InstallTabsL());
        if (err) mlog(QString("tab: gagal, kode %1").arg(err)); // left/right keys still work
        TRAP(err, ShowTabL(TabIn));
        if (err) mlog(QString("tampilan: gagal, kode %1").arg(err));
    }

    void RefreshL(bool toTop = false)
    {
        if (!engine) return;
        // The sender gave up, or the link broke, while the question was on screen.
        if (engine->phase != Engine::Consent) CloseQuestionL();
        BuildRows();
        page->SetRowsL(rows, toTop);
    }

    void AskConsentL()
    {
        if (!engine || question || engine->phase != Engine::Consent) return;
        TApaTask task(iCoeEnv->WsSession());
        task.SetWgId(iCoeEnv->RootWin().Identifier());
        task.BringToForeground();
        ShowTabL(TabIn);
        QApplication::beep();
        question = new (ELeave) CQuestion;
        const QString text = engine->status;
        TInt answer = 0;
        TRAPD(err, answer = AskLD(question, R_OQS_TERIMA, text));
        question = 0;
        User::LeaveIfError(err);
        if (engine) Call(answer ? "accept" : "reject"); // ignored when the question is no longer open
    }

    void ShowTabL(int index)
    {
        static const char *const titles[TabCount] = { "Open QuickShare", "Kirim", "Riwayat", "Setelan" };
        tab = index;
        if (deco) {
            CAknTabGroup *group = static_cast<CAknTabGroup *>(deco->DecoratedControl());
            if (group->ActiveTabIndex() != index) group->SetActiveTabByIndex(index);
        }
        const QString title = titles[index];
        static_cast<CAknTitlePane *>(StatusPane()->ControlL(TUid::Uid(EEikStatusPaneUidTitle)))->SetTextL(ptr(title));
        RefreshL(true);
    }

private:
    void Call(const char *slot) { QMetaObject::invokeMethod(engine, slot, Qt::QueuedConnection); }
    void Call(const char *slot, const QString &arg) { QMetaObject::invokeMethod(engine, slot, Qt::QueuedConnection, Q_ARG(QString, arg)); }

    void InstallTabsL()
    {
        const TUid id = TUid::Uid(EEikStatusPaneUidNavi);
        if (!StatusPane()->PaneCapabilities(id).IsPresent()) User::Leave(KErrNotSupported);
        CAknNavigationControlContainer *navi = static_cast<CAknNavigationControlContainer *>(StatusPane()->ControlL(id));
        TRect pane;
        AknLayoutUtils::LayoutMetricsRect(AknLayoutUtils::ENaviPane, pane);
        const int side = Max(16, pane.Height() * 70 / 100);
        mlog(QString("tab: panel navi %1x%2, ikon %3").arg(pane.Width()).arg(pane.Height()).arg(side));
        deco = navi->CreateTabGroupL(this);
        CAknTabGroup *group = static_cast<CAknTabGroup *>(deco->DecoratedControl());
        group->SetTabFixedWidthL(KTabWidthWithFourTabs);
        TRgb colour(KRgbWhite);
        AknsUtils::GetCachedColor(AknsUtils::SkinInstance(), colour, KAknsIIDQsnTextColors, EAknsCIQsnTextColorsCG3);
        for (int i = 0; i < TabCount; ++i) {
            const QImage a = tabIcon(i, side, Qt::white); // only its alpha is used
            const TSize size(side, side);
            CFbsBitmap *bmp = new (ELeave) CFbsBitmap;
            CleanupStack::PushL(bmp);
            User::LeaveIfError(bmp->Create(size, EColor16MU));
            CFbsBitmap *mask = new (ELeave) CFbsBitmap;
            CleanupStack::PushL(mask);
            User::LeaveIfError(mask->Create(size, EGray256));
            HBufC8 *row = HBufC8::NewLC(side * 4);
            TPtr8 p(row->Des());
            for (int y = 0; y < side; ++y) {
                const QRgb *src = reinterpret_cast<const QRgb *>(a.scanLine(y));
                p.Zero();
                for (int x = 0; x < side; ++x) {
                    p.Append(TUint8(colour.Blue()));
                    p.Append(TUint8(colour.Green()));
                    p.Append(TUint8(colour.Red()));
                    p.Append(0xFF);
                }
                bmp->SetScanLine(p, y);
                p.Zero();
                for (int x = 0; x < side; ++x) p.Append(TUint8(qAlpha(src[x])));
                mask->SetScanLine(p, y);
            }
            CleanupStack::PopAndDestroy(row);
            group->AddTabL(i, bmp, mask); // takes both bitmaps
            CleanupStack::Pop(2, bmp);
        }
        group->SetActiveTabByIndex(0);
        navi->PushL(*deco);
    }

    void BuildRows()
    {
        rows.clear();
        const bool busy = engine->phase != Engine::Idle;
        // A running transfer stays in sight on every tab.
        if (busy || tab == TabIn || tab == TabOut) {
            QString sub = engine->status.section('\n', 1).replace('\n', ", ");
            if (engine->percent >= 0) sub = QString("%1%, ketuk untuk membatalkan").arg(engine->percent);
            rows << Row(engine->status.section('\n', 0, 0), sub, ActStatus);
        }
        if (tab == TabIn) {
            rows << Row("Terlihat sebagai", engine->name, ActRename)
                 << Row("File disimpan di", QDir::toNativeSeparators(engine->dir));
            if (!engine->last.isEmpty())
                rows << Row("Terakhir diterima", engine->last["title"].toString(), ActOpen, engine->last);
        } else if (tab == TabOut) {
            const QString out = engine->outgoing();
            rows << Row(out.isEmpty() ? QString("Pilih yang mau dikirim") : "Akan dikirim", out.isEmpty() ? QString("File, log, atau teks") : out, ActPick);
            const QVariantList devices = engine->devices();
            foreach (const QVariant &v, devices)
                rows << Row(v.toMap()["name"].toString(), out.isEmpty() ? "Pilih dulu yang mau dikirim" : "Ketuk untuk mengirim", ActSend, v.toMap()["id"]);
            if (devices.isEmpty()) rows << Row("Mencari perangkat...", "Harus di jaringan Wi-Fi yang sama");
        } else if (tab == TabHistory) {
            foreach (const QVariant &v, engine->history)
                rows << Row(v.toMap()["title"].toString(), v.toMap()["info"].toString(), ActOpen, v);
            if (engine->history.isEmpty()) rows << Row("Belum ada riwayat", "Kiriman akan muncul di sini");
        } else {
            rows << Row("Nama perangkat", engine->name, ActRename)
                 << Row("Terima otomatis", engine->autoAccept ? "Aktif" : "Mati", ActAutoAccept)
                 << Row("Sambung ulang Wi-Fi", engine->status.section('\n', 0, 0), ActWifi)
                 << Row("Versi", APP_VERSI);
        }
    }

    // ---------- dialogs ----------

    void CloseQuestionL()
    {
        CQuestion *q = question;
        question = 0; // closing deletes it, and AskConsentL() resumes only later
        if (q) q->CloseL();
    }
    TInt AskLD(CAknQueryDialog *d, TInt resource, const QString &prompt)
    {
        d->PrepareLC(resource);
        d->SetPromptL(ptr(prompt));
        return d->RunLD();
    }
    bool SureL(const QString &prompt) { return AskLD(CAknQueryDialog::NewL(), R_OQS_YAKIN, prompt); }
    void NoteL(const QString &text)
    {
        CAknInformationNote *n = new (ELeave) CAknInformationNote;
        n->ExecuteLD(ptr(text));
    }
    bool TextL(const QString &prompt, QString &text)
    {
        HBufC *buf = HBufC::NewLC(1000);
        TPtr p(buf->Des());
        p.Copy(ptr(text).Left(1000));
        const bool ok = AskLD(CAknTextQueryDialog::NewL(p), R_OQS_TEKS, prompt);
        if (ok) text = str(p).replace(QChar(CEditableText::EParagraphDelimiter), '\n').replace(QChar(CEditableText::ELineBreak), '\n');
        CleanupStack::PopAndDestroy(buf);
        return ok;
    }
    int ChooseL(const QString &heading, const QStringList &items)
    {
        CDesCArrayFlat *array = new (ELeave) CDesCArrayFlat(8);
        CleanupStack::PushL(array);
        foreach (const QString &i, items) array->AppendL(ptr(i.left(120)));
        TInt index = 0;
        CAknListQueryDialog *d = new (ELeave) CAknListQueryDialog(&index);
        d->PrepareLC(R_OQS_DAFTAR);
        d->QueryHeading()->SetTextL(ptr(heading));
        d->SetItemTextArray(array);
        d->SetOwnershipType(ELbmDoesNotOwnItemArray);
        const bool ok = d->RunLD();
        CleanupStack::PopAndDestroy(array);
        return ok ? index : -1;
    }

    void PickFileL()
    {
        TFileName file;
        _LIT(KTitle, "Pilih file");
        const TInt memories = AknCommonDialogsDynMem::EMemoryTypePhone | AknCommonDialogsDynMem::EMemoryTypeInternalMassStorage
                              | AknCommonDialogsDynMem::EMemoryTypeMMCExternal;
        // one at a time; repeat to add more
        if (!AknCommonDialogsDynMem::RunSelectDlgLD(memories, file, KNullDesC, 0, KTitle) || !engine) return;
        Call("addFile", QDir::fromNativeSeparators(str(file)));
        ShowTabL(TabOut);
    }
    void PickLogL()
    {
        const QStringList names = QDir(DATA_DIR).entryList(QStringList() << "*.txt" << "*.log", QDir::Files, QDir::Time);
        if (names.isEmpty()) { NoteL("Tidak ada log di " + QDir::toNativeSeparators(DATA_DIR)); return; }
        const int i = ChooseL("Log terbaru di atas", names);
        if (i < 0 || !engine) return;
        Call("addFile", DATA_DIR + "/" + names[i]);
        ShowTabL(TabOut);
    }
    void TypeTextL()
    {
        QString t = engine->outText;
        if (!TextL("Teks atau tautan:", t) || !engine) return;
        Call("setText", t);
        ShowTabL(TabOut);
    }
    void RenameL()
    {
        QString n = engine->name;
        if (TextL("Nama yang terlihat:", n) && engine) Call("rename", n);
    }
    void CancelL()
    {
        if (SureL("Batalkan transfer ini?") && engine) Call("cancel");
    }

    void OpenL(const QVariantMap &item)
    {
        const QString kind = item["kind"].toString(), value = item["value"].toString();
        if (value.isEmpty()) return;
        if (kind == "file" && !QFile::exists(value)) { NoteL("File sudah tidak ada."); return; }
        const QUrl url = kind == "file" ? QUrl::fromLocalFile(value) : QUrl(value, QUrl::TolerantMode);
        // Links come from the peer: only web links may open. A .sis goes to the Symbian installer, which asks first.
        if (kind == "file" || (kind == "url" && (url.scheme() == "http" || url.scheme() == "https"))) {
            const bool ok = QDesktopServices::openUrl(url);
            mlog(QString("buka %1: %2").arg(kind, ok ? "ok" : "gagal"));
            if (!ok) NoteL("Tidak bisa dibuka. Buka lewat Pengelola file.");
            return;
        }
        QApplication::clipboard()->setText(value);
        NoteL("Disalin ke papan klip.");
    }

    // ---------- events ----------

    void RowChosenL(int index)
    {
        if (!engine || index < 0 || index >= rows.size()) return;
        const Row row = rows[index]; // a copy: the rows may change while a dialog is open
        switch (row.action) {
        case ActStatus:
            if (engine->phase == Engine::Busy) CancelL();
            else NoteL(engine->status);
            break;
        case ActOpen: OpenL(row.data.toMap()); break;
        case ActRename: RenameL(); break;
        case ActAutoAccept:
            QMetaObject::invokeMethod(engine, "setAutoAccept", Qt::QueuedConnection, Q_ARG(bool, !engine->autoAccept));
            break;
        case ActWifi: Call("connectWifi"); break;
        case ActSend:
            if (engine->outgoing().isEmpty()) NoteL("Pilih dulu yang mau dikirim.");
            else Call("sendTo", row.data.toString());
            break;
        case ActPick: {
            const int i = ChooseL("Yang dikirim", QStringList() << "File" << "Log" << "Teks");
            if (!engine) break;
            if (i == 0) PickFileL();
            else if (i == 1) PickLogL();
            else if (i == 2) TypeTextL();
            break;
        }
        default: break;
        }
    }
    void StepTabL(int step) { ShowTabL((tab + step + TabCount) % TabCount); }
    void TabChangedL(TInt index) { if (index != tab) ShowTabL(index); }

    void DynInitMenuPaneL(TInt resource, CEikMenuPane *menu)
    {
        if (resource != R_OQS_MENU || !engine) return;
        const bool busy = engine->phase == Engine::Busy;
        menu->SetItemDimmed(EOqsFile, tab != TabOut || busy);
        menu->SetItemDimmed(EOqsLog, tab != TabOut || busy);
        menu->SetItemDimmed(EOqsText, tab != TabOut || busy);
        menu->SetItemDimmed(EOqsClearOut, tab != TabOut || busy || engine->outgoing().isEmpty());
        menu->SetItemDimmed(EOqsCancel, !busy);
        menu->SetItemDimmed(EOqsClearHistory, tab != TabHistory || engine->history.isEmpty());
        menu->SetItemDimmed(EOqsAbout, tab != TabSettings);
    }
    void HandleCommandL(TInt command)
    {
        switch (command) {
        case EAknSoftkeyExit:
        case EAknCmdExit:
        case EEikCmdExit:
            qApp->quit(); // main() then takes everything down in order
            CloseQuestionL();
            return;
        }
        if (!engine) return;
        switch (command) {
        case EOqsFile: PickFileL(); break;
        case EOqsLog: PickLogL(); break;
        case EOqsText: TypeTextL(); break;
        case EOqsClearOut: Call("clearOutgoing"); break;
        case EOqsCancel: CancelL(); break;
        case EOqsClearHistory: if (SureL("Hapus semua riwayat? File tidak ikut terhapus.") && engine) Call("clearHistory"); break;
        case EOqsAbout: NoteL("Open QuickShare " APP_VERSI ", dari open-quickshare (GPL-3.0)"); break;
        }
    }
    void HandleForegroundEventL(TBool foreground)
    {
        CAknAppUi::HandleForegroundEventL(foreground);
        if (foreground && engine) Call("takeRequest"); // the Send menu plug-in may have left one and brought us here
    }
    void HandleResourceChangeL(TInt type)
    {
        CAknAppUi::HandleResourceChangeL(type);
        if (page) page->HandleResourceChange(type);
        if (type == KEikDynamicLayoutVariantSwitch && page) page->SetRect(ClientRect());
    }
    void HandleStatusPaneSizeChange()
    {
        CAknAppUi::HandleStatusPaneSizeChange();
        if (page) page->SetRect(ClientRect());
    }

    CPage *page;
    CAknNavigationDecorator *deco;
    CQuestion *question;        // the open "Terima?" question
    Engine *engine;
    QList<Row> rows;
    int tab;
};

class CUiDocument : public CAknDocument
{
public:
    explicit CUiDocument(CEikApplication &app) : CAknDocument(app) {}
    CEikAppUi *CreateAppUiL() { return new (ELeave) CUi; }
};

class CUiApplication : public CAknApplication
{
    TUid AppDllUid() const { return RProcess().SecureId().operator TUid(); }
    CApaDocument *CreateDocumentL() { return new (ELeave) CUiDocument(*this); }
    TFileName ResourceFileName() const
    {
        _LIT(KResource, "\\resource\\apps\\oqs_ui.rsc"); // openquickshare.rsc is qmake's, with the menu names only
        TFileName name(TParsePtrC(RProcess().FileName()).Drive());
        name.Append(KResource);
        return name;
    }
};

CApaApplication *newAvkonApplication() { return new CUiApplication; }

// ---------- bridge ----------

static CUi *ui() { return static_cast<CUi *>(CEikonEnv::Static()->EikAppUi()); }

UiBridge::UiBridge(Engine *engine)
{
    connect(engine, SIGNAL(changed()), this, SLOT(onChanged()), Qt::QueuedConnection);
    connect(engine, SIGNAL(consentAsked()), this, SLOT(onConsentAsked()), Qt::QueuedConnection);
    connect(engine, SIGNAL(requestTaken()), this, SLOT(onRequestTaken()), Qt::QueuedConnection);
    ui()->Attach(engine);
}

UiBridge::~UiBridge() { ui()->Attach(0); }

static void report(TInt err) { if (err) mlog(QString("tampilan: kode %1").arg(err)); }
void UiBridge::onChanged() { TRAPD(err, ui()->RefreshL()); report(err); }
void UiBridge::onConsentAsked() { TRAPD(err, ui()->AskConsentL()); report(err); }
void UiBridge::onRequestTaken() { TRAPD(err, ui()->ShowTabL(TabOut)); report(err); }
