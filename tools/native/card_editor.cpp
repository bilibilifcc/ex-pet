#include "cards.h"
#include "card_editor.h"
#include <QtWidgets>
#include <QtConcurrent/QtConcurrentRun>
namespace {

class Maker : public QDialog {
    cards::Draft draft;
    QString app, id;
    QLineEdit *name = new QLineEdit;
    QPlainTextEdit *story = new QPlainTextEdit;
    QLabel *portrait = new QLabel("主立绘预览");
    QLabel *status = new QLabel;
    QComboBox *voice = new QComboBox;
    QFutureWatcher<QString> save;
    QPushButton *pickImage(QString title, QString key) {
        auto b = new QPushButton(title);
        connect(b,&QPushButton::clicked,this,[=] {
            auto path=QFileDialog::getOpenFileName(this,title,{},"图片 (*.png *.jpg *.jpeg *.bmp)");
            if (path.isEmpty()) return;
            try {
                auto image=cards::readImage(path);
                if (key=="icon") draft.icon=path;
                else draft.images[key]=path;
                if (key=="neutral") portrait->setPixmap(QPixmap::fromImage(cards::fit(image,{218,280})));
                b->setText(title+"  ✓");
                b->setToolTip(path);
            } catch (QString e) { status->setText(e); }
        });
        const auto existing=key=="icon"?draft.icon:draft.images.value(key);
        if (!existing.isEmpty()) {
            b->setText(title+"  ✓");
            b->setToolTip(existing);
        }
        if (key!="neutral") {
            b->setContextMenuPolicy(Qt::ActionsContextMenu);
            auto clear=new QAction("恢复使用主立绘",b);
            b->addAction(clear);
            connect(clear,&QAction::triggered,this,[=] {
                if (key=="icon") draft.icon.clear();
                else draft.images.remove(key);
                b->setText(title);
                b->setToolTip({});
            });
        }
        return b;
    }
    QString droppedCard(const QMimeData *mime) const {
        const auto urls=mime->urls();
        if (!id.isEmpty() || urls.size()!=1 || !urls.first().isLocalFile()) return {};
        const auto file=urls.first().toLocalFile();
        return file.endsWith(".json",Qt::CaseInsensitive) ? file : QString();
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if (!droppedCard(e->mimeData()).isEmpty()) e->acceptProposedAction();
    }
    void dropEvent(QDropEvent *e) override {
        const auto file=droppedCard(e->mimeData());
        if (file.isEmpty() || save.isRunning()) return;
        e->setDropAction(Qt::CopyAction);
        e->accept();
        submit(file);
    }
    void closeEvent(QCloseEvent *e) override {
        if (save.isRunning()) e->ignore(); else QDialog::closeEvent(e);
    }
    void reject() override {
        if (!save.isRunning()) QDialog::reject();
    }
    void submit(const QString &jsonFile={}) {
        setEnabled(false);
        status->setText("正在校验并复制资源…");
        save.setFuture(QtConcurrent::run([d=draft,root=app,key=id,jsonFile]() -> QString {
            try {
                if (!key.isEmpty()) cards::update(key,d,root);
                else cards::install(jsonFile.isEmpty()?d:cards::fromJson(jsonFile),root);
                return {};
            } catch (QString e) { return e; }
            catch (...) { return "无法保存角色，请检查资源。"; }
        }));
    }
public:
    Maker(const QString &root, const QString &key, QWidget *parent) : QDialog(parent), app(root), id(key) {
        const bool editing=!id.isEmpty();
        if (editing) draft=cards::load(app,id);
        setWindowTitle("EX桌宠 · 角色卡制作器");
        resize(840,616);
        auto layout=new QVBoxLayout(this);
        layout->setContentsMargins(24,20,24,20);
        layout->setSpacing(12);
        auto title=new QLabel(editing?"编辑角色卡":"创建角色卡");
        title->setStyleSheet("font-size:20px;font-weight:600");
        auto header=new QHBoxLayout;
        header->addWidget(title);
        header->addStretch();
        layout->addLayout(header);
        if (!editing) {
            setAcceptDrops(true);
            auto importCard=new QPushButton("导入角色卡");
            header->addWidget(importCard);
            connect(importCard,&QPushButton::clicked,this,[this] {
                const auto file=QFileDialog::getOpenFileName(this,"选择 JSON 并新增角色",{},"角色卡 (*.json)");
                if (!file.isEmpty()) submit(file);
            });
        }
        auto columns=new QHBoxLayout;
        layout->addLayout(columns,1);
        auto left=new QVBoxLayout;
        columns->addLayout(left);
        portrait->setAlignment(Qt::AlignCenter);
        portrait->setFixedSize(240,298);
        portrait->setStyleSheet("background:#181818;border-radius:14px;color:#aaa");
        if (editing) portrait->setPixmap(QPixmap::fromImage(cards::fit(cards::readImage(draft.images["neutral"]),{218,280})));
        left->addWidget(portrait);
        left->addWidget(pickImage("选择主立绘","neutral"));
        left->addWidget(pickImage("独立图标（可选）","icon"));
        auto grid=new QGridLayout;
        left->addLayout(grid);
        QStringList names{"开心","得意","害羞","生气","难过","惊讶"};
        for(int i=0;i<6;++i) grid->addWidget(pickImage(names[i],cards::emotions[i+1]),i/2,i%2);
        left->addWidget(new QLabel("右键表情或图标可恢复主立绘"));
        columns->addSpacing(16);
        auto right=new QVBoxLayout;
        columns->addLayout(right,1);
        name->setPlaceholderText("角色名称");
        name->setMaxLength(60);
        name->setText(draft.name);
        story->setPlainText(draft.description);
        right->addWidget(name);
        story->setAcceptDrops(false);
        name->setAcceptDrops(false);
        story->setPlaceholderText("填写身份、性格、与用户的关系、说话方式和典型对话。");
        right->addWidget(story,1);
        auto importButton=new QPushButton("从 Markdown 或 TXT 读取设定");
        right->addWidget(importButton);
        connect(importButton,&QPushButton::clicked,this,[this] {
            QFile f(QFileDialog::getOpenFileName(this,"导入设定",{},"设定 (*.md *.txt)"));
            if(f.fileName().isEmpty()) return;
            if(f.size()>65536 || !f.open(QIODevice::ReadOnly)) { status->setText("请使用不超过 64 KiB 的 UTF-8 文本。"); return; }
            story->setPlainText(QString::fromUtf8(f.readAll()));
        });
        voice->addItem("仅文字","none");
        voice->addItem("共用上位机语音资源","shared");
        voice->addItem("导入独立模型 · JP-Extra","custom");
        voice->setCurrentIndex(voice->findData(draft.mode));
        right->addWidget(voice);
        auto model=new QPushButton("选择 model.bin");
        if (!draft.model.isEmpty()) { model->setText("已导入 model.bin · 更换"); model->setToolTip(draft.model); }
        right->addWidget(model);
        auto hint=new QLabel("模型旁需有 index.txt 和 vocab.txt，缺少 dict 时复用主程序词典。");
        hint->setWordWrap(true);
        right->addWidget(hint);
        auto refresh=[=] { model->setVisible(voice->currentIndex()==2); hint->setVisible(voice->currentIndex()==2); };
        connect(voice,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[=](int){ refresh(); });
        refresh();
        connect(model,&QPushButton::clicked,this,[=] {
            auto file=QFileDialog::getOpenFileName(this,"选择语音模型",{},"JP-Extra (*.bin)");
            if(!file.isEmpty()) { draft.model=file; model->setText(QFileInfo(file).fileName()); model->setToolTip(file); }
        });
        auto bottom=new QHBoxLayout;
        if (!editing) status->setText("也可拖入角色卡 JSON 文件直接添加");
        status->setWordWrap(true);
        status->setTextFormat(Qt::PlainText);
        bottom->addWidget(status,1);
        auto create=new QPushButton(editing?"保存修改":"添加到角色库");
        create->setObjectName("primary");
        bottom->addWidget(create);
        layout->addLayout(bottom);
        connect(create,&QPushButton::clicked,this,[this] {
            draft.name=name->text();
            draft.description=story->toPlainText();
            draft.mode=voice->currentData().toString();
            submit();
        });
        connect(&save,&QFutureWatcher<QString>::finished,this,[this] {
            setEnabled(true);
            if (!save.result().isEmpty()) status->setText(save.result());
            else if (!id.isEmpty()) accept();
            else status->setText("已添加。打开上位机「设置 → 角色」刷新并切换。");
        });
    }
};
}

QDialog *createCardEditor(const QString &root, const QString &id, QWidget *parent) {
    return new Maker(root,id,parent);
}
