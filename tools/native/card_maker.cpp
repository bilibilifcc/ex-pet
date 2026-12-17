#include "card_editor.h"
#include "cards.h"
#include <QtWidgets>
#include <windows.h>

int main(int argc,char **argv) {
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication a(argc,argv);
    a.setStyle("Fusion");
    QString root=QDir::cleanPath(a.applicationDirPath()+"/..");
    a.setWindowIcon(QIcon(root+"/resources/assets/icon.png"));
    a.setStyleSheet("QWidget{font:10pt 'Microsoft YaHei UI';background:#090909;color:#eaeaea}"
        "QLineEdit,QPlainTextEdit,QComboBox,QPushButton{border:1px solid #333;background:#181818;padding:8px;border-radius:8px}"
        "QPushButton{background:#272727} QPushButton:hover,QLineEdit:focus,QPlainTextEdit:focus{border-color:#aaa}"
        "QPushButton#primary{color:#090909;background:#f2f2f2;padding:10px 24px;font-weight:bold}");
    std::unique_ptr<QDialog> window(createCardEditor(root));
    window->show();
    std::unique_ptr<QTemporaryDir> scratch;
    if(a.arguments().contains("--self-test")) {
        scratch=std::make_unique<QTemporaryDir>();
        if (!scratch->isValid()) return 1;
        a.setProperty("cardTestLibrary",scratch->filePath("library"));
        auto example=a.arguments().value(a.arguments().indexOf("--self-test")+1);
        if (example.isEmpty()) {
            QFile file(scratch->filePath("card.json"));
            if (!file.open(QIODevice::WriteOnly) ||
                file.write(R"({"format":"ex-pet-card-v1","name":"星澄","description":"测试","images":{"neutral":"portrait.png"}})")<0) return 1;
        } else if (!QFile::copy(example,scratch->filePath("card.json"))) return 1;
        if (!QFile::copy(root+"/resources/assets/icon.png",scratch->filePath("portrait.png"))) return 1;
        QTimer::singleShot(400,window.get(),[&]{
            QDir().mkpath(root+"/.cache");
            if (!window->grab().save(root+"/.cache/maker.png")) { a.exit(1); return; }
            QMimeData mime;
            mime.setUrls({QUrl::fromLocalFile(scratch->filePath("card.json"))});
            QDragEnterEvent enter({4,4},Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(window.get(),&enter);
            QDropEvent drop({4,4},Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(window.get(),&drop);
            if (!drop.isAccepted()) { a.exit(2); return; }
            auto timer=new QTimer(&a);
            QObject::connect(timer,&QTimer::timeout,&a,[&] {
                if (!window->isEnabled()) return;
                auto ids=QDir(cards::library()).entryList(QDir::Dirs|QDir::NoDotAndDotDot);
                a.exit(ids.size()==1 && characterName(cards::path(root,ids.first()))=="星澄" ? 0 : 3);
            });
            timer->start(50);
        });
        QTimer::singleShot(8000,&a,[&]{ a.exit(4); });
    }
    return a.exec();
}
int WINAPI WinMain(HINSTANCE,HINSTANCE,LPSTR,int) { return main(__argc,__argv); }
