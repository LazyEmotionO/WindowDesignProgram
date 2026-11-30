#ifndef IMAGEPROCESSOR_H
#define IMAGEPROCESSOR_H

#include <QImage>
#include <QMainWindow>

class QAction;
class QLabel;
class QScrollArea;

class ImageProcessor : public QMainWindow
{
    Q_OBJECT

public:
    explicit ImageProcessor(QWidget *parent = nullptr);
    ~ImageProcessor() override;

protected:
    void closeEvent(QCloseEvent *event) override;   // 關閉前檢查是否要存檔

private slots:
    void openImage();
    bool saveImage();
    bool saveImageAs();
    void convertToGrayscale();

private:
    void createActions();
    void createMenusAndToolBar();
    void createCentralArea();

    void showImage();                              // 把 currentImage 顯示到 imageLabel
    bool writeImage(const QString &fileName);      // 實際寫檔
    void setCurrentFile(const QString &fileName);  // 記住檔名並更新標題
    bool maybeSave();                              // 有未儲存修改時詢問使用者
    void updateActions();                          // 沒有影像時停用存檔、灰階

    QImage currentImage;    // 目前的影像資料，所有處理都在這裡做
    QString currentFile;    // 目前的檔案路徑，Save 會寫回這裡

    QScrollArea *scrollArea = nullptr;
    QLabel *imageLabel = nullptr;    // 顯示影像
    QLabel *sizeLabel = nullptr;     // 狀態列右側顯示影像尺寸

    QAction *openAct = nullptr;
    QAction *saveAct = nullptr;
    QAction *saveAsAct = nullptr;
    QAction *exitAct = nullptr;
    QAction *grayscaleAct = nullptr;
};
#endif // IMAGEPROCESSOR_H