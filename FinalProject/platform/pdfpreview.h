// ============================================================================
// pdfpreview.h：把 PDF、Word、PowerPoint 的頁面轉成圖片，讓口袋可以直接預覽
// ----------------------------------------------------------------------------
// Qt 的 PDF 模組不支援 MinGW，所以改用 Windows 10 / 11 內建的 PDF 功能
// （Windows.Data.Pdf）。做法是在背景執行一小段 PowerShell，把前幾頁存成 PNG，
// 完成後發出 finished()，由 MainWindow 顯示。整個過程不需要另外安裝任何東西。
// Word 與 PowerPoint 檔先請電腦上安裝的 Office 轉成 PDF（關閉巨集、唯讀），再走同一套流程。
// 轉檔在另一個程式裡進行：PDF 有問題時只會轉檔失敗，不會讓 EdgeFlow 當掉。
// 所屬層級：平台層
// ============================================================================
#ifndef PDFPREVIEW_H
#define PDFPREVIEW_H

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>

// 前置宣告：標頭檔只用到指標
class QProcess;

// 一個 PDF 的預覽結果
struct PdfPages
{
    enum class State { Loading, Ready, Failed };  // 轉檔中、完成、失敗

    State state = State::Loading;
    QStringList images;  // 每一頁的 PNG 路徑（最多 PdfPreview::kMaxPages 頁）
    int pageCount = 0;  // PDF 總頁數
    QString error;  // 失敗原因（State::Failed 時）
};

class PdfPreview : public QObject
{
    Q_OBJECT

public:
    static constexpr int kMaxPages = 1;  // 預覽幾頁。EdgeFlow 的定位是快速收集與查看，只看第一頁就能認出是哪份檔案

    explicit PdfPreview(QObject *parent = nullptr);
    ~PdfPreview() override;  // 還在轉檔時先停止

    // 需要用哪個 Office 程式轉檔："word"（.doc、.docx）、"powerpoint"（.ppt、.pptx），其他檔案為空字串
    static QString officeApp(const QString &path);
    static bool isPdf(const QString &path);  // 看檔案開頭是不是 "%PDF-"

    // 取得預覽結果。第一次要求時開始轉檔並回傳 Loading，完成後發出 finished()；
    // 轉過的會直接回傳，檔案內容有變動才重新轉
    PdfPages pages(const QString &path);
    void prepare(const QString &path);  // 先在背景轉好（剛收到檔案時使用），之後要看就不用等
    void forget(const QString &path);  // 忘記之前的結果，下次要求時重新轉檔（失敗後「再試一次」使用）
    void clearPending() { m_pending.clear(); }  // 取消還沒開始的轉檔（使用者已經改看別的片段）

signals:
    void finished(const QString &path);  // 某個 PDF 轉檔結束（成功或失敗）

private:
    bool rejectBrokenOffice(const QString &path);  // 有密碼或損壞的 .docx / .pptx：記成失敗並回傳 true
    void startNext();  // 開始轉下一個（一次只轉一個）
    void finish(bool ok);  // 目前這個轉檔結束
    static QString cacheKey(const QString &path);  // 路徑 + 大小 + 修改時間

    QTemporaryDir m_dir;  // 圖片暫存資料夾，程式結束時自動刪除
    QHash<QString, PdfPages> m_cache;  // cacheKey → 結果
    QStringList m_pending;  // 使用者正在等的檔案，優先轉
    QStringList m_background;  // 提前準備的檔案，沒有人在等時才轉；切換片段時不會被取消
    QString m_currentPath;  // 正在轉的 PDF；空字串表示沒有
    QString m_currentKey;  // 正在轉的 cacheKey
    QString m_currentDir;  // 正在轉的輸出資料夾
    QProcess *m_process = nullptr;  // PowerShell
    QTimer m_timeout;  // 轉太久就放棄
};

#endif // PDFPREVIEW_H
