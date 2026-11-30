#include "imageprocessor.h"

#include <QAction>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QScrollArea>
#include <QStatusBar>
#include <QStyle>
#include <QToolBar>

ImageProcessor::ImageProcessor(QWidget *parent)
    : QMainWindow(parent)
{
    createActions();
    createMenusAndToolBar();
    createCentralArea();

    sizeLabel = new QLabel(tr("No image"));
    statusBar()->addPermanentWidget(sizeLabel);
    statusBar()->showMessage(tr("Ready"));

    setCurrentFile(QString());
    resize(1000, 700);
    updateActions();
}

ImageProcessor::~ImageProcessor() = default;

// ---------------------------------------------------------------------------
// 建立畫面
// ---------------------------------------------------------------------------

void ImageProcessor::createActions()
{
    openAct = new QAction(style()->standardIcon(QStyle::SP_DialogOpenButton), tr("&Open..."), this);
    openAct->setShortcut(QKeySequence::Open);
    openAct->setStatusTip(tr("Open an image file"));
    connect(openAct, &QAction::triggered, this, &ImageProcessor::openImage);

    saveAct = new QAction(style()->standardIcon(QStyle::SP_DialogSaveButton), tr("&Save"), this);
    saveAct->setShortcut(QKeySequence::Save);
    saveAct->setStatusTip(tr("Save the image"));
    connect(saveAct, &QAction::triggered, this, &ImageProcessor::saveImage);

    saveAsAct = new QAction(tr("Save &As..."), this);
    saveAsAct->setShortcut(QKeySequence(tr("Ctrl+Shift+S")));
    saveAsAct->setStatusTip(tr("Save the image to a new file"));
    connect(saveAsAct, &QAction::triggered, this, &ImageProcessor::saveImageAs);

    exitAct = new QAction(tr("E&xit"), this);
    exitAct->setShortcut(QKeySequence(tr("Ctrl+Q")));
    exitAct->setStatusTip(tr("Exit the application"));
    connect(exitAct, &QAction::triggered, this, &QWidget::close);

    grayscaleAct = new QAction(tr("&Grayscale"), this);
    grayscaleAct->setShortcut(QKeySequence(tr("Ctrl+G")));
    grayscaleAct->setStatusTip(tr("Convert the image to grayscale"));
    connect(grayscaleAct, &QAction::triggered, this, &ImageProcessor::convertToGrayscale);
}

void ImageProcessor::createMenusAndToolBar()
{
    QMenu *fileMenu = menuBar()->addMenu(tr("&File"));
    fileMenu->addAction(openAct);
    fileMenu->addAction(saveAct);
    fileMenu->addAction(saveAsAct);
    fileMenu->addSeparator();
    fileMenu->addAction(exitAct);

    QMenu *imageMenu = menuBar()->addMenu(tr("&Image"));
    imageMenu->addAction(grayscaleAct);

    // 工具列和選單共用同一批 QAction，啟用狀態會自動同步
    QToolBar *toolBar = addToolBar(tr("Main Toolbar"));
    toolBar->setObjectName("mainToolBar");
    toolBar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    toolBar->addAction(openAct);
    toolBar->addAction(saveAct);
    toolBar->addSeparator();
    toolBar->addAction(grayscaleAct);
}

void ImageProcessor::createCentralArea()
{
    imageLabel = new QLabel(tr("Open an image to start\n(File > Open or Ctrl+O)"));
    imageLabel->setAlignment(Qt::AlignCenter);
    imageLabel->setStyleSheet("QLabel { color: gray; font-size: 14pt; }");

    // 圖比視窗大時出現捲軸；圖比視窗小時置中顯示
    scrollArea = new QScrollArea;
    scrollArea->setWidget(imageLabel);
    scrollArea->setWidgetResizable(true);
    setCentralWidget(scrollArea);
}

// ---------------------------------------------------------------------------
// 開啟
// ---------------------------------------------------------------------------

void ImageProcessor::openImage()
{
    if (!maybeSave())
        return;

    const QString fileName = QFileDialog::getOpenFileName(
        this, tr("Open Image"), QDir::homePath(),
        tr("Images (*.png *.jpg *.jpeg *.bmp *.gif);;All Files (*)"));
    if (fileName.isEmpty())
        return;   // 使用者按取消

    QImageReader reader(fileName);
    reader.setAutoTransform(true);   // 依照片內的方向資訊自動轉正（手機拍的照片常需要）
    const QImage image = reader.read();
    if (image.isNull()) {
        QMessageBox::warning(this, tr("Open Image"),
                             tr("Cannot open %1:\n%2")
                                 .arg(QDir::toNativeSeparators(fileName), reader.errorString()));
        return;
    }

    currentImage = image;
    showImage();
    setCurrentFile(fileName);
    updateActions();
    statusBar()->showMessage(tr("Opened %1").arg(QFileInfo(fileName).fileName()), 3000);
}

void ImageProcessor::showImage()
{
    // QImage 負責存資料、做處理；顯示前轉成 QPixmap 交給 QLabel
    imageLabel->setPixmap(QPixmap::fromImage(currentImage));
    sizeLabel->setText(tr("%1 x %2").arg(currentImage.width()).arg(currentImage.height()));
}

// ---------------------------------------------------------------------------
// 儲存
// ---------------------------------------------------------------------------

bool ImageProcessor::saveImage()
{
    if (currentFile.isEmpty())
        return saveImageAs();
    return writeImage(currentFile);
}

bool ImageProcessor::saveImageAs()
{
    QString selectedFilter;
    QString fileName = QFileDialog::getSaveFileName(
        this, tr("Save Image As"), currentFile,
        tr("PNG (*.png);;JPEG (*.jpg *.jpeg);;BMP (*.bmp)"), &selectedFilter);
    if (fileName.isEmpty())
        return false;

    // 沒有輸入副檔名時，依選擇的格式補上，否則 QImage::save() 不知道要存成哪種格式
    if (QFileInfo(fileName).suffix().isEmpty()) {
        if (selectedFilter.startsWith("JPEG"))
            fileName += ".jpg";
        else if (selectedFilter.startsWith("BMP"))
            fileName += ".bmp";
        else
            fileName += ".png";
    }

    if (!writeImage(fileName))
        return false;
    setCurrentFile(fileName);
    return true;
}

bool ImageProcessor::writeImage(const QString &fileName)
{
    if (!currentImage.save(fileName)) {   // 依副檔名決定存檔格式
        QMessageBox::warning(this, tr("Save Image"),
                             tr("Cannot save %1").arg(QDir::toNativeSeparators(fileName)));
        return false;
    }
    setWindowModified(false);
    statusBar()->showMessage(tr("Saved %1").arg(QFileInfo(fileName).fileName()), 3000);
    return true;
}

// ---------------------------------------------------------------------------
// 灰階
// ---------------------------------------------------------------------------

void ImageProcessor::convertToGrayscale()
{
    if (currentImage.isNull())
        return;
    if (currentImage.isGrayscale()) {   // 修改 1：已經是灰階就不再處理
        statusBar()->showMessage(tr("The image is already grayscale"), 3000);
        return;
    }
    // 先統一轉成 32 位元格式，每個像素都是一個 QRgb（0xAARRGGBB）
    QImage image = currentImage.convertToFormat(QImage::Format_ARGB32);

    for (int y = 0; y < image.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));   // 第 y 列的像素
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = line[x];
            // 依人眼對紅、綠、藍的敏感度加權：Gray = 0.299R + 0.587G + 0.114B
            //const int gray = (299 * qRed(p) + 587 * qGreen(p) + 114 * qBlue(p)) / 1000;
            // 修改 2：+500 讓除法四捨五入，而不是直接捨去
            const int gray = (299 * qRed(p) + 587 * qGreen(p) + 114 * qBlue(p) + 500) / 1000;
            line[x] = qRgba(gray, gray, gray, qAlpha(p));   // 保留原本的透明度
        }
    }

    currentImage = image;
    showImage();
    setWindowModified(true);   // 標題出現 *，提醒還沒存檔
    statusBar()->showMessage(tr("Converted to grayscale"), 3000);
}

// ---------------------------------------------------------------------------
// 狀態管理
// ---------------------------------------------------------------------------

void ImageProcessor::setCurrentFile(const QString &fileName)
{
    currentFile = fileName;
    setWindowModified(false);
    const QString shownName = fileName.isEmpty() ? tr("Untitled") : QFileInfo(fileName).fileName();
    setWindowTitle(tr("%1[*] - Image Processor").arg(shownName));   // [*] 在未儲存時顯示 *
}

void ImageProcessor::updateActions()
{
    const bool hasImage = !currentImage.isNull();
    saveAct->setEnabled(hasImage);
    saveAsAct->setEnabled(hasImage);
    grayscaleAct->setEnabled(hasImage);
}

bool ImageProcessor::maybeSave()
{
    if (!isWindowModified())
        return true;

    const QMessageBox::StandardButton ret = QMessageBox::warning(
        this, tr("Image Processor"),
        tr("The image has been modified.\nDo you want to save your changes?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);

    if (ret == QMessageBox::Save)
        return saveImage();   // 存檔成功才繼續
    return ret == QMessageBox::Discard;
}

void ImageProcessor::closeEvent(QCloseEvent *event)
{
    if (maybeSave())
        event->accept();
    else
        event->ignore();   // 使用者按取消，視窗不關閉
}