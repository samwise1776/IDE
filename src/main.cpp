#include <QtCore>
#include <QtNetwork>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QClipboard>
#include <QSyntaxHighlighter>
#include <QQuickTextDocument>

using Message = QJsonObject;
static QString uid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
static constexpr int MaxAtoms = 200000;
static constexpr int MaxFrame = 24 * 1024 * 1024;

class CodeHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    explicit CodeHighlighter(QObject *parent) : QSyntaxHighlighter(parent) {}

    Q_INVOKABLE void attach(QQuickTextDocument *document) {
        if (document) setDocument(document->textDocument());
    }

protected:
    void highlightBlock(const QString &line) override {
        static const QRegularExpression tokens(
            R"re(("[^"\]*(?:\.[^"\]*)*"|'[^'\]*(?:\.[^'\]*)*')|(//.*|#.*)|\b(class|struct|def|function|import|from|return|if|else|while|for|let|const|var|public|private|static|void|int|bool|auto|true|false|null|None|True|False|async|await|fn|use|match|mut|pub|impl|export|interface|enum|new|switch|break|continue|throw|try|catch)\b|\b(0x[\da-fA-F]+|\d+(?:\.\d+)?)\b)re");
        const QColor colors[] = {QColor("#acd58c"), QColor("#8596a8"), QColor("#c7a6ff"), QColor("#f3bb82")};
        auto matches = tokens.globalMatch(line);
        while (matches.hasNext()) {
            auto match = matches.next();
            for (int group = 1; group <= 4; ++group) {
                if (match.capturedStart(group) < 0) continue;
                setFormat(match.capturedStart(group), match.capturedLength(group), colors[group - 1]);
                break;
            }
        }
    }
};

struct Atom {
    QString id;
    QChar value;
    bool removed = false;
};

struct File {
    QString id, name, path, saved;
    QList<Atom> atoms;
    bool crlf = false;

    QString text(QList<QString> *ids = nullptr) const {
        QString value;
        for (const auto &atom : atoms) {
            if (atom.removed) continue;
            value += atom.value;
            if (ids) ids->append(atom.id);
        }
        return value;
    }

    // Deletions retain their IDs so a concurrent insertion can still use its anchor.
    bool apply(const Message &edit) {
        QString prefix = edit["op"].toString();
        QString left = edit["left"].toString();
        auto units = edit["insert"].toArray();
        if (prefix.isEmpty() || prefix.size() > 40 || atoms.size() + units.size() > MaxAtoms)
            return false;
        int anchor = -1;
        const QString first = prefix + "/0";
        for (int i = 0; i < atoms.size(); ++i) {
            if (atoms[i].id == left) anchor = i;
            if (atoms[i].id == first) return false;
        }
        if (!left.isEmpty() && anchor < 0) return false;
        QSet<QString> deleted;
        for (const auto &id : edit["delete"].toArray()) deleted.insert(id.toString());
        QList<Atom> result;
        result.reserve(atoms.size() + units.size());
        auto insert = [&] {
            int i = 0;
            for (const auto &unit : units)
                result.append({prefix + "/" + QString::number(i++), QChar(unit.toInt())});
        };
        if (anchor < 0) insert();
        for (int i = 0; i < atoms.size(); ++i) {
            auto atom = atoms[i];
            atom.removed |= deleted.contains(atom.id);
            result.append(atom);
            if (i == anchor) insert();
        }
        atoms = std::move(result);
        return true;
    }
};

class IDE : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList tabs READ tabs NOTIFY changed)
    Q_PROPERTY(QString active MEMBER active NOTIFY changed)
    Q_PROPERTY(QString content READ content NOTIFY changed)
    Q_PROPERTY(QString status MEMBER status NOTIFY changed)
    Q_PROPERTY(QString address MEMBER address NOTIFY changed)
    Q_PROPERTY(QString accent MEMBER accent NOTIFY changed)
    Q_PROPERTY(bool guest MEMBER guest NOTIFY changed)
    Q_PROPERTY(bool ready MEMBER ready NOTIFY changed)
    Q_PROPERTY(bool hosting READ hosting NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(int people MEMBER people NOTIFY changed)

public:
    IDE() {
        connect(&server, &QTcpServer::newConnection, this, &IDE::accept);
        connect(&watcher, &QFileSystemWatcher::fileChanged, this, &IDE::theme);
        connect(&watcher, &QFileSystemWatcher::directoryChanged, this, &IDE::theme);
        theme();
        newFile();
    }

    QVariantList tabs() const {
        QVariantList list;
        for (const auto &id : order) {
            const auto &file = files[id];
            list.append(QVariantMap{{"id", id}, {"name", file.name},
                {"dirty", !guest && file.text() != file.saved}});
        }
        return list;
    }
    QString content() const { return projected().text(); }
    bool hosting() const { return server.isListening(); }
    bool dirty() const {
        if (guest) return !pending.isEmpty();
        for (const auto &file : files) if (file.text() != file.saved) return true;
        return false;
    }

    Q_INVOKABLE void select(const QString &id) {
        if (files.contains(id)) { active = id; emit changed(); }
    }
    Q_INVOKABLE void newFile() {
        if (!guest) add(tr("Untitled %1").arg(files.size() + 1), {}, {});
    }
    Q_INVOKABLE void closeFile() {
        if (hosting()) return report(tr("Stop sharing before closing a shared tab."));
        if (guest || !files.contains(active) || files[active].text() != files[active].saved)
            return report(tr("Save the active file before closing it."));
        broadcast({{"type", "close"}, {"id", active}});
        remove(active);
    }
    Q_INVOKABLE void open(const QUrl &url) {
        if (guest) return;
        QString path = url.toLocalFile();
        for (const auto &file : std::as_const(files))
            if (file.path == path) return select(file.id);
        QFile input(path);
        if (!input.open(QIODevice::ReadOnly)) return report(input.errorString());
        auto bytes = input.read(MaxAtoms * 2 + 1);
        QStringDecoder decode(QStringDecoder::Utf8);
        QString value = decode(bytes);
        if (decode.hasError() || value.contains(QChar(0)) || value.size() > MaxAtoms / 2 ||
            bytes.size() > MaxAtoms * 2)
            return report(tr("Choose a UTF-8 text file of up to %1 characters.").arg(MaxAtoms / 2));
        const bool crlf = value.contains("\r\n");
        value.replace("\r\n", "\n");
        value.replace(u'\r', u'\n');
        add(QFileInfo(path).fileName(), path, value);
        files[active].crlf = crlf;
    }
    Q_INVOKABLE bool needsPath() const { return files.value(active).path.isEmpty(); }
    Q_INVOKABLE void save(const QUrl &url) {
        if (guest || !files.contains(active)) return;
        auto &file = files[active];
        QString path = url.isEmpty() ? file.path : url.toLocalFile();
        if (path.isEmpty()) return;
        for (const auto &other : std::as_const(files))
            if (other.id != active && other.path == path)
                return report(tr("This path is already open in a different tab."));
        QString value = file.text();
        QSaveFile output(path);
        if (!output.open(QIODevice::WriteOnly)) return report(output.errorString());
        QByteArray bytes = (file.crlf ? QString(value).replace("\n", "\r\n") : value).toUtf8();
        if (output.write(bytes) != bytes.size() || !output.commit()) return report(output.errorString());
        file.path = path;
        file.name = QFileInfo(path).fileName();
        file.saved = value;
        broadcast({{"type", "name"}, {"id", active}, {"name", file.name}});
        report(tr("Saved %1").arg(file.name));
    }

    Q_INVOKABLE void edit(const QString &value) {
        if (!ready || !files.contains(active)) return;
        QList<QString> ids;
        File view = projected();
        QString old = view.text(&ids);
        if (old == value) return;
        int start = 0, tail = 0;
        while (start < old.size() && start < value.size() && old[start] == value[start]) ++start;
        while (tail < old.size() - start && tail < value.size() - start &&
               old[old.size() - 1 - tail] == value[value.size() - 1 - tail]) ++tail;
        QJsonArray deleted, inserted;
        for (int i = start; i < old.size() - tail; ++i) deleted.append(ids[i]);
        for (int i = start; i < value.size() - tail; ++i) inserted.append(int(value[i].unicode()));
        if (view.atoms.size() + inserted.size() > MaxAtoms)
            return report(tr("The file reached the session edit limit. Save and reopen it to continue."));
        Message op{{"type", "edit"}, {"id", active}, {"op", uid()},
                   {"left", start ? ids[start - 1] : QString()}, {"delete", deleted}, {"insert", inserted}};
        if (guest) {
            pending.append(op);
            send(upstream, op);
        } else if (files[active].apply(op)) {
            broadcast(op);
        }
        emit changed();
    }

    Q_INVOKABLE void host(int port) {
        if (guest || hosting()) return;
        if (!server.listen(QHostAddress::AnyIPv4, port)) return report(server.errorString());
        code = uid().left(12);
        QStringList addresses;
        for (const auto &ip : QNetworkInterface::allAddresses())
            if (ip.protocol() == QAbstractSocket::IPv4Protocol && !ip.isLoopback())
                addresses.append(ip.toString());
        if (addresses.isEmpty()) addresses.append("127.0.0.1");
        address = tr("%1  ·  Port %2  ·  Code %3").arg(addresses.join(" / ")).arg(server.serverPort()).arg(code);
        report(tr("Hosting on your local network"));
    }
    quint16 serverPort() const { return server.serverPort(); }
    QString joinCode() const { return code; }

    Q_INVOKABLE void copyCode() {
        if (hosting()) QGuiApplication::clipboard()->setText(code);
    }
    Q_INVOKABLE void stop() {
        server.close();
        const auto peers = clients;
        for (auto *peer : peers) peer->disconnectFromHost();
        address.clear();
        report(tr("Sharing stopped"));
    }
    Q_INVOKABLE void join(const QString &host, int port, const QString &key) {
        if (upstream || hosting() || dirty())
            return report(tr("Save any changes and use a separate window to join."));
        guest = true;
        ready = false;
        people = 0;
        auto *socket = new QTcpSocket(this);
        upstream = socket;
        wire(socket);
        connect(socket, &QTcpSocket::connected, this, [socket, key] {
            send(socket, {{"type", "join"}, {"code", key.trimmed()}});
        });
        connect(socket, &QTcpSocket::errorOccurred, this, [this, socket] {
            if (socket != upstream) return;
            report(socket->errorString());
            if (socket->state() == QAbstractSocket::UnconnectedState) detach(socket);
        });
        socket->connectToHost(host.trimmed(), port);
        report(tr("Connecting to %1…").arg(host.trimmed()));
    }

signals:
    void changed();

private:
    QHash<QString, File> files;
    QStringList order;
    QList<Message> pending;
    QString active, status = tr("Local workspace"), address, code, accent = "#FFD60A";
    bool guest = false, ready = true;
    int people = 1;
    QTcpServer server;
    QSet<QTcpSocket *> clients;
    QTcpSocket *upstream = nullptr;
    QFileSystemWatcher watcher;

    void report(const QString &value) { status = value; emit changed(); }

    void theme() {
        QString dir = QDir::homePath() + "/.local/state/omarchy/current";
        QString path = dir + "/theme/colors.toml";
        if (QFileInfo::exists(dir) && !watcher.directories().contains(dir)) watcher.addPath(dir);
        if (QFileInfo::exists(path) && !watcher.files().contains(path)) watcher.addPath(path);
        QFile input(path);
        if (input.open(QIODevice::ReadOnly)) {
            auto match = QRegularExpression("accent\\s*=\\s*\"(#[0-9a-fA-F]{6})\"")
                .match(QString::fromUtf8(input.readAll()));
            if (match.hasMatch()) accent = match.captured(1);
        }
        emit changed();
    }

    File projected() const {
        File view = files.value(active);
        for (const auto &edit : pending)
            if (edit["id"].toString() == active) view.apply(edit);
        return view;
    }

    void add(const QString &name, const QString &path, const QString &value) {
        File file{uid(), name, path, value, {}};
        for (int i = 0; i < value.size(); ++i) file.atoms.append({QString::number(i), value[i]});
        order.append(file.id);
        active = file.id;
        files.insert(file.id, file);
        broadcast(snapshot(file));
        emit changed();
    }
    void remove(QString id) {
        order.removeAll(id);
        files.remove(id);
        if (active == id) active = order.value(0);
        emit changed();
    }
    static Message snapshot(const File &file) {
        QJsonArray atoms;
        for (const auto &atom : file.atoms)
            atoms.append(QJsonArray{atom.id, int(atom.value.unicode()), atom.removed});
        return {{"type", "file"}, {"id", file.id}, {"name", file.name}, {"atoms", atoms}};
    }

    static void send(QTcpSocket *socket, const Message &message) {
        auto data = QJsonDocument(message).toJson(QJsonDocument::Compact);
        if (data.size() > MaxFrame || socket->bytesToWrite() > MaxFrame) {
            socket->abort();
            return;
        }
        data.append('\n');
        socket->write(data);
    }
    void broadcast(const Message &message) {
        const auto peers = clients;
        for (auto *peer : peers) send(peer, message);
    }
    void counts() {
        people = clients.size() + 1;
        broadcast({{"type", "people"}, {"count", people}});
        emit changed();
    }
    void detach(QTcpSocket *socket) {
        if (socket == upstream) {
            upstream = nullptr;
            ready = false;
            people = 0;
            emit changed();
        } else if (clients.remove(socket)) {
            counts();
        }
        socket->deleteLater();
    }
    void accept() {
        while (auto *socket = server.nextPendingConnection()) {
            wire(socket);
            QTimer::singleShot(5000, socket, [this, socket] {
                if (!clients.contains(socket)) socket->disconnectFromHost();
            });
        }
    }
    void wire(QTcpSocket *socket) {
        socket->setReadBufferSize(MaxFrame + 2);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            while (socket->canReadLine()) {
                auto message = QJsonDocument::fromJson(socket->readLine(MaxFrame + 2));
                if (!message.isObject()) { socket->abort(); return; }
                receive(socket, message.object());
            }
            if (socket->bytesAvailable() > MaxFrame) socket->abort();
        });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            if (socket == upstream && ready) status = tr("Disconnected. Your last view is available to copy.");
            detach(socket);
        });
    }
    void receive(QTcpSocket *socket, const Message &message) {
        QString type = message["type"].toString();
        QString id = message["id"].toString();
        if (socket != upstream) {
            if (clients.contains(socket)) {
                if (type != "edit" || !files.contains(id) || !files[id].apply(message)) {
                    socket->disconnectFromHost();
                } else {
                    broadcast(message);
                    emit changed();
                }
                return;
            }
            if (!hosting() || type != "join" || clients.size() >= 3 || message["code"].toString() != code) {
                send(socket, {{"type", "denied"}});
                socket->disconnectFromHost();
                return;
            }
            clients.insert(socket);
            send(socket, {{"type", "welcome"}});
            for (const auto &key : order) send(socket, snapshot(files[key]));
            send(socket, {{"type", "ready"}});
            counts();
            return;
        }
        if (type == "denied") return report(tr("Incorrect join code or session is full."));
        if (type == "welcome") {
            pending.clear();
            files.clear();
            order.clear();
            active.clear();
        } else if (type == "file") {
            File file{id, message["name"].toString(), {}, {}, {}};
            for (const auto &value : message["atoms"].toArray()) {
                auto atom = value.toArray();
                if (atom.size() == 3)
                    file.atoms.append({atom[0].toString(), QChar(atom[1].toInt()), atom[2].toBool()});
            }
            files.insert(id, file);
            order.append(id);
            if (active.isEmpty()) active = id;
        } else if (type == "ready") {
            ready = true;
            return report(tr("Connected to shared workspace"));
        } else if (type == "people") {
            people = message["count"].toInt();
        } else if (type == "close") {
            return remove(id);
        } else if (type == "name" && files.contains(id)) {
            files[id].name = message["name"].toString();
        } else if (type == "edit" && files.contains(id)) {
            pending.removeIf([&](const Message &op) { return op["op"] == message["op"]; });
            if (!files[id].apply(message)) socket->abort();
        }
        emit changed();
    }
};

static bool until(const std::function<bool()> &condition) {
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 3000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(1);
    }
    return condition();
}

static int selfTest() {
    IDE host, first, second, third, extra;
    host.edit("ab");
    host.host(0);
    const auto port = host.serverPort();
    if (!port) return 1;
    for (auto *guest : {&first, &second, &third}) {
        guest->join("127.0.0.1", port, host.joinCode());
        if (!until([&] { return guest->content() == "ab" && guest->property("ready").toBool(); }))
            return 2;
    }
    extra.join("127.0.0.1", port, host.joinCode());
    if (!until([&] { return extra.property("status").toString().contains("full"); })) return 3;

    first.edit("aXb");
    second.edit("aYb");
    third.edit("b");
    if (!until([&] {
        const QString value = host.content();
        return (value == "XYb" || value == "YXb") &&
            first.content() == value && second.content() == value && third.content() == value &&
            !first.dirty() && !second.dirty() && !third.dirty();
    })) return 4;

    host.newFile();
    host.edit("second file");
    if (!until([&] { return third.tabs().size() == 2; })) return 5;
    third.select(host.property("active").toString());
    if (third.content() != "second file" || first.content() == third.content()) return 6;
    third.edit("second file ✓");
    first.edit(first.content() + "!");
    if (!until([&] { return host.content() == "second file ✓" && second.content().endsWith("!"); }))
        return 7;

    QTemporaryDir directory;
    QString path = directory.filePath("sample.txt");
    host.save(QUrl::fromLocalFile(path));
    QFile output(path);
    if (!output.open(QIODevice::ReadOnly) || output.readAll() != QString("second file ✓").toUtf8())
        return 8;
    host.stop();
    if (!until([&] { return !third.property("ready").toBool(); })) return 9;
    qInfo() << "Four-person collaboration, concurrent edits, independent tabs, and saving passed.";
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && QByteArray(argv[1]) == "--self-test") {
        QCoreApplication app(argc, argv);
        return selfTest();
    }
    QGuiApplication app(argc, argv);
    app.setApplicationName("Pair IDE");
    app.setDesktopFileName("pairide");
    QQuickStyle::setStyle("Material");
    IDE ide;
    CodeHighlighter highlighter(&app);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("ide", &ide);
    engine.rootContext()->setContextProperty("highlighter", &highlighter);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    if (app.arguments().size() == 2)
        ide.open(QUrl::fromLocalFile(QFileInfo(app.arguments()[1]).absoluteFilePath()));
    return app.exec();
}
#include "main.moc"
