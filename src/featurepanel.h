/**
 * @file featurepanel.h
 * @brief Alle Features der Kamera als Baum.
 */
#pragma once

#include "cameracontrol.h"

#include <QHash>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QTreeView;

/// @brief Zeigt nur Features bis zu einer Stufe, die zum Suchtext passen, und die Kategorien dazu.
class FeatureFilter : public QSortFilterProxyModel {
    Q_OBJECT

public:
    explicit FeatureFilter(QObject* parent = nullptr);
    /// @brief Setzt den Suchtext. @param text Teil von Name, Anzeigename oder Kategorie
    void setText(const QString& text);
    /// @brief Setzt die Stufe. @param level Höchster gezeigter Wert, siehe #gtw_visibility
    void setLevel(int level);

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

private:
    QString text;   ///< Suchtext
    int level = 0;  ///< Stufe
};

/// @brief Eingabe passend zum Typ des Features.
class FeatureDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;
    /// @brief Welches Feature gerade bearbeitet wird. @return Name oder leer
    const QString& editing() const { return current; }

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void destroyEditor(QWidget* editor, const QModelIndex& index) const override;
    void setEditorData(QWidget* editor, const QModelIndex& index) const override;
    void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /// @brief Lage des Schiebereglers in einem Feld. @param cell Das Feld @return Linker Teil des Felds
    static QRect sliderRect(const QRect& cell) { return cell.adjusted(4, 2, -cell.width() * 11 / 20, -2); }

signals:
    /// @brief Der Benutzer hat etwas eingegeben. @param name Feature @param text Eingabe, bei ENUM der Name des Eintrags
    void entered(QString name, QString text) const;

private:
    void paintName(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

    mutable QString current;  ///< Wird gerade bearbeitet
};

/// @brief Baum mit Suche, Stufe, Modul und Beschreibung. Liest nur, was gerade zu sehen ist.
class FeaturePanel : public QWidget {
    Q_OBJECT

public:
    explicit FeaturePanel(QWidget* parent = nullptr);
    /// @brief Verbindet sich mit einer Kamera. @param control Die Steuerung oder nullptr
    void setControl(CameraControl* control);

protected:
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void load();
    void fill(const FeatureCatalog& catalog);
    void refresh();
    void update(const FeatureSnapshot& f);
    void enter(const QString& name, const QString& text);
    void activate(const QModelIndex& index);
    void describe();
    void showMessage(const QString& text);
    void slide(QPointF pos, bool finished);

    CameraControl* control = nullptr;       ///< Steuerung der offenen Kamera
    bool loaded = false;                    ///< Das gewählte Modul ist geladen oder angefordert
    QStandardItemModel model;               ///< Kategorien und Features
    FeatureFilter filter;                   ///< Suche und Stufe
    FeatureDelegate delegate;               ///< Eingabefelder
    QHash<QString, QStandardItem*> values;  ///< Feature -> Feld mit dem Wert
    QPersistentModelIndex sliding;          ///< Feld, dessen Regler gerade gezogen wird
    QTimer refreshTimer;                    ///< Liest die sichtbaren Werte
    QLineEdit* search;                      ///< Suchtext
    QComboBox* level;                       ///< Stufe
    QComboBox* module;                      ///< Modul
    QTreeView* tree;                        ///< Der Baum
    QLabel* message;                        ///< Letzter Fehler
    QLabel* details;                        ///< Beschreibung des gewählten Features
};
