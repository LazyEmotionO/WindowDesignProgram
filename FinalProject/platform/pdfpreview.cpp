// ============================================================================
// pdfpreview.cpp：用 Windows 內建功能把 PDF 轉成圖片的實作
// ----------------------------------------------------------------------------
// 檔案路徑用環境變數交給 PowerShell，不直接拼進指令：
// 檔名是別台電腦傳來的，拼進指令的話，特殊檔名可能會被當成指令執行。
// ============================================================================
#include "pdfpreview.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>

// 匿名命名空間：只在本檔使用的常數與輔助函式
namespace {
constexpr int kTimeoutMs = 60000;  // PDF：60 秒還沒轉完就放棄
constexpr int kOfficeTimeoutMs = 120000;  // Word、PowerPoint 要先啟動 Office，給 2 分鐘
constexpr int kMaxBackground = 20;  // 最多排隊準備幾個檔案，避免一次收到太多時一直在背景轉
constexpr int kRenderWidth = 1600;  // 每頁圖片的寬度（像素），比顯示的大，字才清楚

// PowerShell 指令分成三段。Windows.Data.Pdf 的函式都是「非同步」的，
// Wait-Operation / Wait-Action 負責等它們做完。成功時印出總頁數，失敗時印出原因並以代碼 1 結束。
//   PDF：            準備 → 畫成圖片
//   Word、PowerPoint：準備 → 用 Office 轉成 PDF → 畫成圖片（PowerPoint 只要第一頁時直接存成圖片）

// 第一段：準備工作
const char kStartScript[] = R"PS(
$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false) } catch { }
try {
$ProgressPreference = 'SilentlyContinue'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
[void][Windows.Storage.StorageFile, Windows.Storage, ContentType = WindowsRuntime]
[void][Windows.Storage.Streams.InMemoryRandomAccessStream, Windows.Storage.Streams, ContentType = WindowsRuntime]
[void][Windows.Data.Pdf.PdfDocument, Windows.Data.Pdf, ContentType = WindowsRuntime]
[void][Windows.Data.Pdf.PdfPageRenderOptions, Windows.Data.Pdf, ContentType = WindowsRuntime]
$asTask = [System.WindowsRuntimeSystemExtensions].GetMethods() |
    Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 }
$asTaskOperation = $asTask | Where-Object { $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } | Select-Object -First 1
$asTaskAction = $asTask | Where-Object { $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncAction' } | Select-Object -First 1
function Wait-Operation($operation, $type) {
    $task = $asTaskOperation.MakeGenericMethod($type).Invoke($null, @($operation))
    $task.Wait()
    return $task.Result
}
function Wait-Action($action) {
    $asTaskAction.Invoke($null, @($action)).Wait()
}
$total = 0
$firstPage = Join-Path $env:EDGEFLOW_PDF_OUT 'page-001.png'
)PS";

// 第二段（只有 Word、PowerPoint）：轉成 source.pdf
//   AutomationSecurity = 3：強制關閉巨集（檔案可能是別台電腦傳來的）
//   Word 每次都會開一個新的、看不見的程式，用完就關；
//   PowerPoint 同時只能有一個，可能會共用使用者正在開的那個，
//   所以只有「原本沒有在執行」時才關閉它，並把巨集設定還原。
//   轉檔途中使用者可能剛好也打開檔案，而且用到同一個程式：還有別的檔案開著就不關。
const char kOfficeScript[] = R"PS(
$source = $env:EDGEFLOW_PDF
$converted = Join-Path $env:EDGEFLOW_PDF_OUT 'source.pdf'
$isWord = $env:EDGEFLOW_OFFICE -eq 'word'
$processName = if ($isWord) { 'WINWORD' } else { 'POWERPNT' }
$before = @(Get-Process $processName -ErrorAction SilentlyContinue | ForEach-Object { $_.Id })
try {
    $app = if ($isWord) { New-Object -ComObject Word.Application } else { New-Object -ComObject PowerPoint.Application }
} catch { throw 'NO_OFFICE' }
$started = @(Get-Process $processName -ErrorAction SilentlyContinue | Where-Object { $before -notcontains $_.Id } | ForEach-Object { $_.Id })
if ($isWord -and $started.Count -eq 1) {
    [System.IO.File]::WriteAllText((Join-Path $env:EDGEFLOW_PDF_OUT 'office.pid'), [string]$started[0])
}
$security = $app.AutomationSecurity
$document = $null
try {
    $app.AutomationSecurity = 3
    if ($isWord) {
        $app.Visible = $false
        $app.DisplayAlerts = 0
        $document = $app.Documents.Open($source, $false, $true, $false, 'edgeflow-no-password')
        $total = [int]$document.ComputeStatistics(2)
        $to = [Math]::Max(1, [Math]::Min($total, [int]$env:EDGEFLOW_PDF_MAX))
        $document.ExportAsFixedFormat($converted, 17, $false, 0, 3, 1, $to)
        $document.Saved = $true
    } else {
        $document = $app.Presentations.Open($source, -1, 0, 0)
        $total = [int]$document.Slides.Count
        # 只要第一頁時，直接把第一張投影片存成圖片，不必把整份轉成 PDF；不行才走 PDF
        $exported = $false
        if ([int]$env:EDGEFLOW_PDF_MAX -eq 1) {
            try {
                $width = [int]$env:EDGEFLOW_PDF_WIDTH
                $height = [int]($width * $document.PageSetup.SlideHeight / $document.PageSetup.SlideWidth)
                $document.Slides.Item(1).Export($firstPage, 'PNG', $width, $height)
                $exported = Test-Path -LiteralPath $firstPage
            } catch { }
        }
        if (-not $exported) { $document.SaveAs($converted, 32) }
    }
} finally {
    if ($document) { try { $document.Close() } catch { } }
    try { $app.AutomationSecurity = $security } catch { }
    $stillOpen = 0
    try { $stillOpen = if ($isWord) { $app.Documents.Count } else { $app.Presentations.Count } } catch { }
    if ($stillOpen -gt 0) {
        if ($isWord) { try { $app.DisplayAlerts = -1; $app.Visible = $true } catch { } }
    } elseif ($isWord -or $before.Count -eq 0) { try { $app.Quit() } catch { } }
    [void][System.Runtime.InteropServices.Marshal]::ReleaseComObject($app)
}
$env:EDGEFLOW_PDF = $converted
)PS";

// 第三段：把 PDF 的前幾頁存成 PNG（PowerPoint 已經存好第一頁時跳過）
const char kRenderScript[] = R"PS(
if (-not (Test-Path -LiteralPath $firstPage)) {
$file = Wait-Operation ([Windows.Storage.StorageFile]::GetFileFromPathAsync($env:EDGEFLOW_PDF)) ([Windows.Storage.StorageFile])
$pdf = Wait-Operation ([Windows.Data.Pdf.PdfDocument]::LoadFromFileAsync($file)) ([Windows.Data.Pdf.PdfDocument])
$last = [Math]::Min([int]$pdf.PageCount, [int]$env:EDGEFLOW_PDF_MAX)
for ($i = 0; $i -lt $last; $i++) {
    $page = $pdf.GetPage([uint32]$i)
    $options = [Windows.Data.Pdf.PdfPageRenderOptions]::new()
    $options.DestinationWidth = [uint32]$env:EDGEFLOW_PDF_WIDTH
    $memory = [Windows.Storage.Streams.InMemoryRandomAccessStream]::new()
    Wait-Action ($page.RenderToStreamAsync($memory, $options))
    $reader = [System.IO.WindowsRuntimeStreamExtensions]::AsStream($memory)
    $reader.Position = 0
    $output = [System.IO.File]::Create((Join-Path $env:EDGEFLOW_PDF_OUT ('page-{0:d3}.png' -f ($i + 1))))
    $reader.CopyTo($output)
    $output.Close()
    $reader.Close()
    $page.Dispose()
}
}
if ($total -lt 1) { $total = [int]$pdf.PageCount }
[Console]::Out.Write($total)
} catch {
    $reason = $_.Exception
    while ($reason.InnerException) { $reason = $reason.InnerException }
    [Console]::Out.Write($reason.Message)
    exit 1
}
)PS";

// PowerShell 的完整路徑：不靠 PATH 搜尋，避免執行到別的同名程式
QString powerShellPath()
{
    const QString root = qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows"));
    return root + QStringLiteral("\\System32\\WindowsPowerShell\\v1.0\\powershell.exe");
}

// -EncodedCommand 要求的格式：UTF-16（小端序）再轉成 Base64
QString encodedScript(bool office)
{
    const QString script = QString::fromLatin1(kStartScript) + QString::fromLatin1(office ? kOfficeScript : "")
                           + QString::fromLatin1(kRenderScript);
    const QByteArray utf16(reinterpret_cast<const char *>(script.utf16()), script.size() * 2);
    return QString::fromLatin1(utf16.toBase64());
}

// 中途停止時，把這次轉檔「自己開的」Office 也關掉，免得它一直留在背景。
// office.pid 只在確定是我們開的時候才會寫入，所以不會關到使用者正在用的 Word 或 PowerPoint
void stopStartedOffice(const QString &dir)
{
    QFile file(QDir(dir).filePath(QStringLiteral("office.pid")));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const int pid = file.readAll().trimmed().toInt();
    if (pid > 0)
        QProcess::startDetached(qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows")) + QStringLiteral("\\System32\\taskkill.exe"),
                                {QStringLiteral("/F"), QStringLiteral("/PID"), QString::number(pid)});
}
} // namespace

QString PdfPreview::officeApp(const QString &path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("doc") || suffix == QLatin1String("docx"))
        return QStringLiteral("word");
    if (suffix == QLatin1String("ppt") || suffix == QLatin1String("pptx"))
        return QStringLiteral("powerpoint");
    return QString();
}

PdfPreview::PdfPreview(QObject *parent)
    : QObject(parent)
{
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] { finish(false); });
}

PdfPreview::~PdfPreview()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(2000);
        stopStartedOffice(m_currentDir);
    }
}

bool PdfPreview::isPdf(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.read(5) == "%PDF-";
}

QString PdfPreview::cacheKey(const QString &path)
{
    const QFileInfo info(path);
    const QString text = QStringLiteral("%1|%2|%3").arg(info.absoluteFilePath()).arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex());
}

// .docx / .pptx 其實是 ZIP 壓縮檔，開頭一定是 "PK"。不是的話代表有密碼或已損壞，
// 直接記成失敗並回傳 true，免得 Office 在背景跳出沒人看得到的密碼視窗而卡住
bool PdfPreview::rejectBrokenOffice(const QString &path)
{
    if (officeApp(path).isEmpty() || !path.endsWith(QLatin1Char('x'), Qt::CaseInsensitive))
        return false;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly) && file.read(2) == "PK")
        return false;
    PdfPages failed;
    failed.state = PdfPages::State::Failed;
    failed.error = tr("檔案有密碼或已損壞");
    m_cache.insert(cacheKey(path), failed);
    return true;
}

PdfPages PdfPreview::pages(const QString &path)
{
    const QString key = cacheKey(path);
    const auto it = m_cache.constFind(key);
    if (it != m_cache.constEnd())
        return *it;
    if (rejectBrokenOffice(path))
        return m_cache.value(key);
    // 還沒轉過：排進等待清單（正在轉的不用再排）
    if (key != m_currentKey && !m_pending.contains(path))
        m_pending.append(path);
    startNext();
    return PdfPages();
}

void PdfPreview::prepare(const QString &path)
{
    if (m_background.size() >= kMaxBackground || m_background.contains(path))
        return;
    m_background.append(path);
    startNext();
}

void PdfPreview::forget(const QString &path)
{
    m_cache.remove(cacheKey(path));
}

void PdfPreview::startNext()
{
    if (m_process)
        return;
    // 使用者正在等的優先，其次才是提前準備的；已經轉好的跳過
    m_currentPath.clear();
    while (m_currentPath.isEmpty() && !(m_pending.isEmpty() && m_background.isEmpty())) {
        const QString next = !m_pending.isEmpty() ? m_pending.takeFirst() : m_background.takeFirst();
        if (!m_cache.contains(cacheKey(next)) && !rejectBrokenOffice(next))
            m_currentPath = next;
    }
    if (m_currentPath.isEmpty())
        return;
    m_currentKey = cacheKey(m_currentPath);
    m_currentDir = m_dir.filePath(m_currentKey);
    QDir(m_currentDir).removeRecursively();  // 「再試一次」時清掉上次留下的檔案
    QDir().mkpath(m_currentDir);

    // Word、PowerPoint：先複製一份到暫存資料夾再開，原檔不會被鎖住，也不會被改到
    const QString office = officeApp(m_currentPath);
    QString input = QFileInfo(m_currentPath).absoluteFilePath();
    if (!office.isEmpty()) {
        const QString copy = QDir(m_currentDir).filePath(QStringLiteral("source.") + QFileInfo(m_currentPath).suffix().toLower());
        if (QFile::copy(input, copy))
            input = copy;
    }

    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("EDGEFLOW_PDF"), QDir::toNativeSeparators(input));
    environment.insert(QStringLiteral("EDGEFLOW_OFFICE"), office);
    environment.insert(QStringLiteral("EDGEFLOW_PDF_OUT"), QDir::toNativeSeparators(m_currentDir));
    environment.insert(QStringLiteral("EDGEFLOW_PDF_MAX"), QString::number(kMaxPages));
    environment.insert(QStringLiteral("EDGEFLOW_PDF_WIDTH"), QString::number(kRenderWidth));

    m_process = new QProcess(this);
    m_process->setProcessEnvironment(environment);
    connect(m_process, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit && exitCode == 0);
    });
    // 啟動失敗時不會有 finished 訊號，要另外處理；延到下一輪事件迴圈，避免在 pages() 裡就發出通知
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(false);
    }, Qt::QueuedConnection);
    m_timeout.start(office.isEmpty() ? kTimeoutMs : kOfficeTimeoutMs);
    m_process->start(powerShellPath(), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                                       QStringLiteral("-WindowStyle"), QStringLiteral("Hidden"),
                                       QStringLiteral("-EncodedCommand"), encodedScript(!office.isEmpty())});
}

void PdfPreview::finish(bool ok)
{
    if (!m_process)
        return;
    m_timeout.stop();
    PdfPages result;
    const QString output = QString::fromUtf8(m_process->readAllStandardOutput()).simplified();
    const QDir dir(m_currentDir);
    const QStringList names = dir.entryList({QStringLiteral("page-*.png")}, QDir::Files, QDir::Name);
    for (const QString &name : names)
        result.images.append(dir.filePath(name));
    result.state = ok && !result.images.isEmpty() ? PdfPages::State::Ready : PdfPages::State::Failed;
    result.pageCount = qMax(output.toInt(), int(result.images.size()));
    if (result.state == PdfPages::State::Failed)
        result.error = output == QLatin1String("NO_OFFICE") ? tr("這台電腦沒有安裝電腦版的 Word 或 PowerPoint")
                       : !output.isEmpty()                  ? output
                       : m_process->state() != QProcess::NotRunning ? tr("轉換太久，已停止")
                                                                    : m_process->errorString();

    // 逾時的情況 PowerShell 還在跑：先切斷訊號再結束它
    m_process->disconnect(this);
    if (m_process->state() != QProcess::NotRunning) {
        m_process->kill();
        stopStartedOffice(m_currentDir);
    }
    m_process->deleteLater();
    m_process = nullptr;

    const QString path = m_currentPath;
    m_cache.insert(m_currentKey, result);
    m_currentPath.clear();
    m_currentKey.clear();
    emit finished(path);
    startNext();
}
