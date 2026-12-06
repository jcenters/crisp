// Adapted from Omacut's file picker interface (https://github.com/omacom/omacut).

#pragma once

#include <QObject>
#include <QUrl>

class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~FilePicker() = default;

    virtual void openMedia() = 0;
    virtual void exportMedia(const QUrl &suggestedUrl, bool videoOutput) = 0;

signals:
    void openSelected(const QUrl &url);
    void exportSelected(const QUrl &url);
    void failed(const QString &message);
};
