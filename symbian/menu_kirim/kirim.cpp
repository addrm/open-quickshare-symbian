// "Quick Share" entry in the system Send menu (File manager, Photos, ...): a SendUI sending-service ECom plug-in.
// It is loaded into every application that shows the Send menu, so it does as little as possible:
// write the chosen paths to KRequest, then start (or bring forward) the Open QuickShare app, which reads them.
#include <e32base.h>
#include <f32file.h>
#include <coemain.h>
#include <apgcli.h>
#include <apacmdln.h>
#include <apgtask.h>
#include <txtrich.h>
#include <utf.h>
#include <ecom/implementationproxy.h>
#include <CSendingService.h>
#include <CSendingServiceInfo.h>
#include <TSendingCapabilities.h>
#include <CMessageData.h>

const TUid KService = { 0xE0A15E03 };   // implementation uid in e0a15e02.rss
const TUid KApp = { 0xE0A15E01 };       // quickshare.pro
_LIT(KMenuName, "Quick Share");
_LIT(KAppExe, "openquickshare.exe");
// UTF-8 lines: "F<path>" per file, or "T<text>" up to the end. Read by MainWindow::takeRequest().
_LIT(KRequest, "C:\\data\\oqs_kirim.txt");
_LIT(KRequestTmp, "C:\\data\\oqs_kirim.tmp");
_LIT(KCopyDir, "C:\\data\\Quick Share\\kirim\\");
_LIT(KPrivate, "\\private\\");
const TInt KMaxText = 20000;

class CKirim : public CSendingService
    {
public:
    static CKirim* NewL(TSendingServiceParams* aParams)
        { return new (ELeave) CKirim(aParams->iCoeEnv, aParams->iSingleton); }
    void PopulateServicesListL(RPointerArray<CSendingServiceInfo>& aList);
    void CreateAndSendMessageL(TUid aServiceUid, const CMessageData* aData, TBool aEmbedded);
    TUid ServiceProviderId() const { return KService; }
private:
    CKirim(CCoeEnv& aEnv, CSendUiSingleton& aSingleton) : CSendingService(aEnv, aSingleton) {}
    void WriteL(RFile& aOut, const TDesC8& aTag, const TDesC& aText);
    void WriteHandleL(RFile& aOut, const RFile& aFile);
    void StartAppL();
    };

void CKirim::PopulateServicesListL(RPointerArray<CSendingServiceInfo>& aList)
    {
    CSendingServiceInfo* info = CSendingServiceInfo::NewLC();
    info->SetServiceId(KService);
    info->SetServiceProviderId(KService);
    info->SetServiceNameL(KMenuName);
    info->SetServiceMenuNameL(KMenuName);
    info->SetServiceCapabilities(TSendingCapabilities(0, 0, // no size limits
        TSendingCapabilities::ESupportsAttachments | TSendingCapabilities::ESupportsBodyText));
    aList.AppendL(info);
    CleanupStack::Pop(info);
    }

void CKirim::WriteL(RFile& aOut, const TDesC8& aTag, const TDesC& aText)
    {
    HBufC8* utf8 = CnvUtfConverter::ConvertFromUnicodeToUtf8L(aText);
    CleanupStack::PushL(utf8);
    User::LeaveIfError(aOut.Write(aTag));
    User::LeaveIfError(aOut.Write(*utf8));
    User::LeaveIfError(aOut.Write(_L8("\n")));
    CleanupStack::PopAndDestroy(utf8);
    }

// Open handles: pass on the path, unless the app could not open it (another application's private folder).
void CKirim::WriteHandleL(RFile& aOut, const RFile& aFile)
    {
    TFileName name;
    User::LeaveIfError(aFile.FullName(name));
    if (name.FindF(KPrivate) != 2)
        {
        WriteL(aOut, _L8("F"), name);
        return;
        }
    RFs& fs = iCoeEnv.FsSession();
    TInt err = fs.MkDirAll(KCopyDir);
    if (err != KErrAlreadyExists) User::LeaveIfError(err);
    TFileName target(KCopyDir);
    target.Append(TParsePtrC(name).NameAndExt());
    RFile copy;
    User::LeaveIfError(copy.Replace(fs, target, EFileWrite));
    CleanupClosePushL(copy);
    HBufC8* buf = HBufC8::NewLC(32 * 1024);
    TPtr8 p(buf->Des());
    TInt pos = 0;
    do  {
        User::LeaveIfError(aFile.Read(pos, p));
        User::LeaveIfError(copy.Write(p));
        pos += p.Length();
        } while (p.Length() > 0);
    CleanupStack::PopAndDestroy(2, &copy);
    WriteL(aOut, _L8("F"), target);
    }

void CKirim::CreateAndSendMessageL(TUid aServiceUid, const CMessageData* aData, TBool)
    {
    if (!aData || aServiceUid != KService) return;
    RFs& fs = iCoeEnv.FsSession();
    RFile out;
    User::LeaveIfError(out.Replace(fs, KRequestTmp, EFileWrite));
    CleanupClosePushL(out);
    const CDesCArray& paths = aData->AttachmentArray();
    const RArray<RFile>& handles = aData->AttachmentHandleArray();
    TInt i;
    for (i = 0; i < paths.Count(); ++i) WriteL(out, _L8("F"), paths[i]);
    for (i = 0; i < handles.Count(); ++i) WriteHandleL(out, handles[i]);
    const CRichText* body = aData->BodyText();
    if (paths.Count() + handles.Count() == 0 && body && body->DocumentLength() > 0)
        {
        HBufC* text = HBufC::NewLC(Min(body->DocumentLength(), KMaxText));
        TPtr p(text->Des());
        body->Extract(p, 0, p.MaxLength());
        WriteL(out, _L8("T"), p);
        CleanupStack::PopAndDestroy(text);
        }
    CleanupStack::PopAndDestroy(&out);
    fs.Delete(KRequest);
    User::LeaveIfError(fs.Rename(KRequestTmp, KRequest)); // the app never sees a half-written request
    StartAppL();
    }

void CKirim::StartAppL()
    {
    TApaTaskList list(iCoeEnv.WsSession());
    TApaTask task = list.FindApp(KApp);
    if (task.Exists())
        {
        task.BringToForeground();
        return;
        }
    RApaLsSession ls;
    User::LeaveIfError(ls.Connect());
    CleanupClosePushL(ls);
    CApaCommandLine* cmd = CApaCommandLine::NewLC();
    cmd->SetExecutableNameL(KAppExe);
    cmd->SetCommandL(EApaCommandRun);
    User::LeaveIfError(ls.StartApp(*cmd));
    CleanupStack::PopAndDestroy(2, &ls);
    }

const TImplementationProxy KTable[] = { { { 0xE0A15E03 }, (TProxyNewLPtr) CKirim::NewL } };

EXPORT_C const TImplementationProxy* ImplementationGroupProxy(TInt& aCount)
    {
    aCount = sizeof(KTable) / sizeof(KTable[0]);
    return KTable;
    }
