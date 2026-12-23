#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QStringList>
class Studio;

// Lets AI assistants read songs, never change them (mcp.cpp).
class McpServer {
public:
    explicit McpServer(const QStringList& folders);
    QStringList folders() const { return roots; }
    QByteArray handle(const QByteArray& line);  // one message in, the reply out; empty if there is none
private:
    QStringList roots;
    QString find(const QString& song, QString* err) const;
    bool open(const QJsonObject& args, Studio& st, QString* file, QStringList* notes, QString* err) const;
    QJsonObject listSongs(QString* err) const;
    QJsonObject getSong(const QJsonObject& args, QString* err) const;
    QJsonObject getNotes(const QJsonObject& args, QString* err) const;
    QJsonObject analyze(const QJsonObject& args, QString* err) const;
};
int mcpMain(int argc, char** argv);  // tonewright --mcp [folder…]
