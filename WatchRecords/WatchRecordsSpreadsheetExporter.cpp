#include "WatchRecordsSpreadsheetExporter.h"

#include "WatchDatabase.h"
#include "MovementType.h"
#include "WatchAnalysis/PositionCharacteristicCalculator.h"
#include "WatchAnalysis/PositionSetDefinition.h"
#include "WatchAnalysis/PositionPresentation.h"
#include "WatchAnalysis/WatchAnalysisCommon.h"

#include <QByteArray>
#include <QDate>
#include <QDateTime>
#include <QFileInfo>
#include <QIODevice>
#include <QMap>
#include <QSaveFile>
#include <QStringList>
#include <QTime>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace
{
constexpr int kMaximumMeasurementRowsPerSheet = 200000;
constexpr int kMaximumExcelSheets = 65000;

void setError(QString* errorMessage, const QString& message)
{
    if (errorMessage)
        *errorMessage = message;
}

QString cleanXmlText(const QString& value)
{
    QString cleaned;
    cleaned.reserve(value.size());
    for (const QChar character : value)
    {
        const ushort code = character.unicode();
        if (code == 0x09 || code == 0x0A || code == 0x0D || code >= 0x20)
            cleaned.append(character);
    }
    return cleaned;
}

QString xmlEscaped(const QString& value)
{
    QString escaped = cleanXmlText(value);
    escaped.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    escaped.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    escaped.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    escaped.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    escaped.replace(QLatin1Char('\''), QStringLiteral("&apos;"));
    return escaped;
}

QString isoUtc(const QDateTime& value)
{
    if (!value.isValid())
        return QString();
    return value.toUTC().toString(Qt::ISODateWithMs);
}

QString movementTypeText(ChronoPulse::MovementType movementType)
{
    return movementType == ChronoPulse::MovementType::Tourbillon
        ? QStringLiteral("Tourbillon")
        : QStringLiteral("Standard");
}

QString columnName(int zeroBasedColumn)
{
    QString result;
    int column = zeroBasedColumn + 1;
    while (column > 0)
    {
        const int remainder = (column - 1) % 26;
        result.prepend(QChar::fromLatin1(static_cast<char>('A' + remainder)));
        column = (column - 1) / 26;
    }
    return result;
}

void appendLittleEndian16(QByteArray* destination, quint16 value)
{
    destination->append(static_cast<char>(value & 0xFF));
    destination->append(static_cast<char>((value >> 8) & 0xFF));
}

void appendLittleEndian32(QByteArray* destination, quint32 value)
{
    destination->append(static_cast<char>(value & 0xFF));
    destination->append(static_cast<char>((value >> 8) & 0xFF));
    destination->append(static_cast<char>((value >> 16) & 0xFF));
    destination->append(static_cast<char>((value >> 24) & 0xFF));
}

quint32 crc32(const QByteArray& data)
{
    static quint32 table[256] = {};
    static bool tableReady = false;
    if (!tableReady)
    {
        for (quint32 index = 0; index < 256; ++index)
        {
            quint32 value = index;
            for (int bit = 0; bit < 8; ++bit)
            {
                value = (value & 1U)
                    ? (value >> 1U) ^ 0xEDB88320U
                    : value >> 1U;
            }
            table[index] = value;
        }
        tableReady = true;
    }

    quint32 result = 0xFFFFFFFFU;
    for (const char byte : data)
    {
        const quint8 unsignedByte = static_cast<quint8>(byte);
        result = table[(result ^ unsignedByte) & 0xFFU] ^ (result >> 8U);
    }
    return result ^ 0xFFFFFFFFU;
}

void dosDateTime(const QDateTime& dateTime, quint16* dosDate, quint16* dosTime)
{
    const QDateTime local = dateTime.isValid()
        ? dateTime.toLocalTime()
        : QDateTime::currentDateTime();
    const QDate date = local.date();
    const QTime time = local.time();
    const int year = qBound(1980, date.year(), 2107);

    *dosDate = static_cast<quint16>(((year - 1980) << 9)
                                   | (date.month() << 5)
                                   | date.day());
    *dosTime = static_cast<quint16>((time.hour() << 11)
                                   | (time.minute() << 5)
                                   | (time.second() / 2));
}

class SimpleZipWriter final
{
public:
    explicit SimpleZipWriter(const QString& filePath)
        : mFile(filePath)
    {
    }

    bool open(QString* errorMessage)
    {
        if (mFile.open(QIODevice::WriteOnly))
            return true;

        setError(errorMessage,
                 QStringLiteral("Unable to create '%1': %2")
                     .arg(QFileInfo(mFile.fileName()).fileName(), mFile.errorString()));
        return false;
    }

    bool addFile(const QString& archivePath,
                 const QByteArray& data,
                 QString* errorMessage)
    {
        const QByteArray name = archivePath.toUtf8();
        if (name.isEmpty() || name.size() > std::numeric_limits<quint16>::max())
        {
            setError(errorMessage, QStringLiteral("Invalid XLSX archive entry name."));
            return false;
        }
        if (data.size() < 0
            || static_cast<quint64>(data.size()) > std::numeric_limits<quint32>::max()
            || static_cast<quint64>(mFile.pos()) > std::numeric_limits<quint32>::max())
        {
            setError(errorMessage,
                     QStringLiteral("The spreadsheet is too large for the XLSX ZIP format."));
            return false;
        }

        CentralEntry entry;
        entry.name = name;
        entry.crc = crc32(data);
        entry.size = static_cast<quint32>(data.size());
        entry.offset = static_cast<quint32>(mFile.pos());
        dosDateTime(QDateTime::currentDateTime(), &entry.date, &entry.time);

        QByteArray header;
        appendLittleEndian32(&header, 0x04034B50U);
        appendLittleEndian16(&header, 20);
        appendLittleEndian16(&header, 0x0800); // UTF-8 entry name.
        appendLittleEndian16(&header, 0);      // Stored; no compression.
        appendLittleEndian16(&header, entry.time);
        appendLittleEndian16(&header, entry.date);
        appendLittleEndian32(&header, entry.crc);
        appendLittleEndian32(&header, entry.size);
        appendLittleEndian32(&header, entry.size);
        appendLittleEndian16(&header, static_cast<quint16>(name.size()));
        appendLittleEndian16(&header, 0);
        header.append(name);

        if (mFile.write(header) != header.size()
            || mFile.write(data) != data.size())
        {
            setError(errorMessage,
                     QStringLiteral("Unable to write the XLSX file: %1")
                         .arg(mFile.errorString()));
            return false;
        }

        mEntries.push_back(entry);
        return true;
    }

    bool finish(QString* errorMessage)
    {
        if (mEntries.size() > std::numeric_limits<quint16>::max())
        {
            setError(errorMessage, QStringLiteral("The spreadsheet contains too many ZIP entries."));
            return false;
        }

        const qint64 centralDirectoryOffset64 = mFile.pos();
        if (centralDirectoryOffset64 < 0
            || static_cast<quint64>(centralDirectoryOffset64)
                > std::numeric_limits<quint32>::max())
        {
            setError(errorMessage, QStringLiteral("The spreadsheet archive is too large."));
            return false;
        }

        for (const CentralEntry& entry : std::as_const(mEntries))
        {
            QByteArray header;
            appendLittleEndian32(&header, 0x02014B50U);
            appendLittleEndian16(&header, 20);
            appendLittleEndian16(&header, 20);
            appendLittleEndian16(&header, 0x0800);
            appendLittleEndian16(&header, 0);
            appendLittleEndian16(&header, entry.time);
            appendLittleEndian16(&header, entry.date);
            appendLittleEndian32(&header, entry.crc);
            appendLittleEndian32(&header, entry.size);
            appendLittleEndian32(&header, entry.size);
            appendLittleEndian16(&header, static_cast<quint16>(entry.name.size()));
            appendLittleEndian16(&header, 0);
            appendLittleEndian16(&header, 0);
            appendLittleEndian16(&header, 0);
            appendLittleEndian16(&header, 0);
            appendLittleEndian32(&header, 0);
            appendLittleEndian32(&header, entry.offset);
            header.append(entry.name);

            if (mFile.write(header) != header.size())
            {
                setError(errorMessage,
                         QStringLiteral("Unable to finalize the XLSX file: %1")
                             .arg(mFile.errorString()));
                return false;
            }
        }

        const qint64 centralDirectoryEnd64 = mFile.pos();
        const qint64 centralDirectorySize64 = centralDirectoryEnd64 - centralDirectoryOffset64;
        if (centralDirectorySize64 < 0
            || static_cast<quint64>(centralDirectorySize64)
                > std::numeric_limits<quint32>::max())
        {
            setError(errorMessage, QStringLiteral("The spreadsheet archive is too large."));
            return false;
        }

        QByteArray end;
        appendLittleEndian32(&end, 0x06054B50U);
        appendLittleEndian16(&end, 0);
        appendLittleEndian16(&end, 0);
        appendLittleEndian16(&end, static_cast<quint16>(mEntries.size()));
        appendLittleEndian16(&end, static_cast<quint16>(mEntries.size()));
        appendLittleEndian32(&end, static_cast<quint32>(centralDirectorySize64));
        appendLittleEndian32(&end, static_cast<quint32>(centralDirectoryOffset64));
        appendLittleEndian16(&end, 0);

        if (mFile.write(end) != end.size())
        {
            setError(errorMessage,
                     QStringLiteral("Unable to finish the XLSX file: %1")
                         .arg(mFile.errorString()));
            return false;
        }

        if (!mFile.commit())
        {
            setError(errorMessage,
                     QStringLiteral("Unable to save the XLSX file: %1")
                         .arg(mFile.errorString()));
            return false;
        }
        return true;
    }

private:
    struct CentralEntry
    {
        QByteArray name;
        quint32 crc = 0;
        quint32 size = 0;
        quint32 offset = 0;
        quint16 date = 0;
        quint16 time = 0;
    };

    QSaveFile mFile;
    QVector<CentralEntry> mEntries;
};

enum CellStyle
{
    DefaultStyle = 0,
    HeaderStyle = 1,
    TitleStyle = 2,
    LabelStyle = 3,
    IntegerStyle = 4,
    DecimalOneStyle = 5,
    DecimalThreeStyle = 6,
    TextStyle = 7,
    WrappedTextStyle = 8
};

struct Cell
{
    enum class Kind
    {
        Empty,
        Text,
        Number
    };

    Kind kind = Kind::Empty;
    QString text;
    double number = 0.0;
    int style = DefaultStyle;

    static Cell empty()
    {
        return {};
    }

    static Cell textCell(const QString& value, int styleId = TextStyle)
    {
        Cell cell;
        cell.kind = Kind::Text;
        cell.text = value;
        cell.style = styleId;
        return cell;
    }

    static Cell numberCell(double value, int styleId)
    {
        if (!std::isfinite(value))
            return empty();
        Cell cell;
        cell.kind = Kind::Number;
        cell.number = value;
        cell.style = styleId;
        return cell;
    }
};

class WorksheetBuilder final
{
public:
    WorksheetBuilder(const QVector<double>& columnWidths,
                     int frozenRows,
                     int autoFilterColumnCount)
        : mAutoFilterColumnCount(autoFilterColumnCount)
    {
        mXml.reserve(65536);
        mXml += "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>";
        mXml += "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">";
        mXml += "<sheetViews><sheetView workbookViewId=\"0\"";
        if (frozenRows > 0)
        {
            mXml += "><pane ySplit=\"";
            mXml += QByteArray::number(frozenRows);
            mXml += "\" topLeftCell=\"A";
            mXml += QByteArray::number(frozenRows + 1);
            mXml += "\" activePane=\"bottomLeft\" state=\"frozen\"/>";
            mXml += "<selection pane=\"bottomLeft\" activeCell=\"A";
            mXml += QByteArray::number(frozenRows + 1);
            mXml += "\" sqref=\"A";
            mXml += QByteArray::number(frozenRows + 1);
            mXml += "\"/></sheetView></sheetViews>";
        }
        else
        {
            mXml += "><selection activeCell=\"A1\" sqref=\"A1\"/>";
            mXml += "</sheetView></sheetViews>";
        }
        mXml += "<sheetFormatPr defaultRowHeight=\"15\"/>";

        if (!columnWidths.isEmpty())
        {
            mXml += "<cols>";
            for (int column = 0; column < columnWidths.size(); ++column)
            {
                mXml += "<col min=\"";
                mXml += QByteArray::number(column + 1);
                mXml += "\" max=\"";
                mXml += QByteArray::number(column + 1);
                mXml += "\" width=\"";
                mXml += QByteArray::number(columnWidths.at(column), 'f', 2);
                mXml += "\" customWidth=\"1\"/>";
            }
            mXml += "</cols>";
        }
        mXml += "<sheetData>";
    }

    void appendRow(const QVector<Cell>& cells, double height = 0.0)
    {
        ++mRow;
        mXml += "<row r=\"";
        mXml += QByteArray::number(mRow);
        mXml += '"';
        if (height > 0.0)
        {
            mXml += " ht=\"";
            mXml += QByteArray::number(height, 'f', 1);
            mXml += "\" customHeight=\"1\"";
        }
        mXml += '>';

        for (int column = 0; column < cells.size(); ++column)
        {
            const Cell& cell = cells.at(column);
            if (cell.kind == Cell::Kind::Empty)
                continue;

            mXml += "<c r=\"";
            mXml += columnName(column).toUtf8();
            mXml += QByteArray::number(mRow);
            mXml += '"';
            if (cell.style != DefaultStyle)
            {
                mXml += " s=\"";
                mXml += QByteArray::number(cell.style);
                mXml += '"';
            }

            if (cell.kind == Cell::Kind::Text)
            {
                mXml += " t=\"inlineStr\"><is><t xml:space=\"preserve\">";
                mXml += xmlEscaped(cell.text).toUtf8();
                mXml += "</t></is></c>";
            }
            else
            {
                mXml += "><v>";
                mXml += QByteArray::number(cell.number, 'g', 15);
                mXml += "</v></c>";
            }
        }
        mXml += "</row>";
    }

    void addMerge(const QString& range)
    {
        if (!range.trimmed().isEmpty())
            mMerges.push_back(range.trimmed());
    }

    QByteArray finish()
    {
        mXml += "</sheetData>";
        if (mAutoFilterColumnCount > 0 && mRow > 0)
        {
            mXml += "<autoFilter ref=\"A1:";
            mXml += columnName(mAutoFilterColumnCount - 1).toUtf8();
            mXml += QByteArray::number(mRow);
            mXml += "\"/>";
        }
        if (!mMerges.isEmpty())
        {
            mXml += "<mergeCells count=\"";
            mXml += QByteArray::number(mMerges.size());
            mXml += "\">";
            for (const QString& range : std::as_const(mMerges))
            {
                mXml += "<mergeCell ref=\"";
                mXml += xmlEscaped(range).toUtf8();
                mXml += "\"/>";
            }
            mXml += "</mergeCells>";
        }
        mXml += "<pageMargins left=\"0.5\" right=\"0.5\" top=\"0.6\" bottom=\"0.6\" header=\"0.3\" footer=\"0.3\"/>";
        mXml += "</worksheet>";
        return mXml;
    }

private:
    QByteArray mXml;
    int mRow = 0;
    int mAutoFilterColumnCount = 0;
    QStringList mMerges;
};

struct WorkbookSheet
{
    QString name;
    QString archivePath;
};

QString safeSheetName(const QString& requested, const QStringList& existingNames)
{
    QString result = requested;
    for (const QChar invalid : QStringLiteral("[]:*?/\\"))
        result.replace(invalid, QLatin1Char('_'));
    result = result.trimmed();
    if (result.isEmpty())
        result = QStringLiteral("Sheet");
    result = result.left(31);

    const QString base = result;
    int suffix = 2;
    while (existingNames.contains(result, Qt::CaseInsensitive))
    {
        const QString suffixText = QStringLiteral(" %1").arg(suffix++);
        const qsizetype available = qMax<qsizetype>(1, 31 - suffixText.size());
        result = base.left(available) + suffixText;
    }
    return result;
}

QByteArray stylesXml()
{
    return QByteArrayLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
        "<numFmts count=\"2\">"
        "<numFmt numFmtId=\"164\" formatCode=\"0.0\"/>"
        "<numFmt numFmtId=\"165\" formatCode=\"0.000\"/>"
        "</numFmts>"
        "<fonts count=\"4\">"
        "<font><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/><scheme val=\"minor\"/></font>"
        "<font><b/><color rgb=\"FFFFFFFF\"/><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/><scheme val=\"minor\"/></font>"
        "<font><b/><color rgb=\"FF17324D\"/><sz val=\"14\"/><name val=\"Calibri\"/><family val=\"2\"/><scheme val=\"minor\"/></font>"
        "<font><b/><color rgb=\"FF17324D\"/><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/><scheme val=\"minor\"/></font>"
        "</fonts>"
        "<fills count=\"4\">"
        "<fill><patternFill patternType=\"none\"/></fill>"
        "<fill><patternFill patternType=\"gray125\"/></fill>"
        "<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FF24577A\"/><bgColor indexed=\"64\"/></patternFill></fill>"
        "<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FFDCEAF4\"/><bgColor indexed=\"64\"/></patternFill></fill>"
        "</fills>"
        "<borders count=\"2\">"
        "<border><left/><right/><top/><bottom/><diagonal/></border>"
        "<border><left style=\"thin\"><color rgb=\"FFC5D0D8\"/></left><right style=\"thin\"><color rgb=\"FFC5D0D8\"/></right><top style=\"thin\"><color rgb=\"FFC5D0D8\"/></top><bottom style=\"thin\"><color rgb=\"FFC5D0D8\"/></bottom><diagonal/></border>"
        "</borders>"
        "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>"
        "<cellXfs count=\"9\">"
        "<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/>"
        "<xf numFmtId=\"0\" fontId=\"1\" fillId=\"2\" borderId=\"1\" xfId=\"0\" applyFont=\"1\" applyFill=\"1\" applyBorder=\"1\" applyAlignment=\"1\"><alignment horizontal=\"center\" vertical=\"center\" wrapText=\"1\"/></xf>"
        "<xf numFmtId=\"0\" fontId=\"2\" fillId=\"3\" borderId=\"1\" xfId=\"0\" applyFont=\"1\" applyFill=\"1\" applyBorder=\"1\" applyAlignment=\"1\"><alignment vertical=\"center\"/></xf>"
        "<xf numFmtId=\"0\" fontId=\"3\" fillId=\"0\" borderId=\"1\" xfId=\"0\" applyFont=\"1\" applyBorder=\"1\" applyAlignment=\"1\"><alignment vertical=\"center\"/></xf>"
        "<xf numFmtId=\"1\" fontId=\"0\" fillId=\"0\" borderId=\"1\" xfId=\"0\" applyNumberFormat=\"1\" applyBorder=\"1\"/>"
        "<xf numFmtId=\"164\" fontId=\"0\" fillId=\"0\" borderId=\"1\" xfId=\"0\" applyNumberFormat=\"1\" applyBorder=\"1\"/>"
        "<xf numFmtId=\"165\" fontId=\"0\" fillId=\"0\" borderId=\"1\" xfId=\"0\" applyNumberFormat=\"1\" applyBorder=\"1\"/>"
        "<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"1\" xfId=\"0\" applyBorder=\"1\" applyAlignment=\"1\"><alignment vertical=\"center\"/></xf>"
        "<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"1\" xfId=\"0\" applyBorder=\"1\" applyAlignment=\"1\"><alignment vertical=\"top\" wrapText=\"1\"/></xf>"
        "</cellXfs>"
        "<cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles>"
        "<dxfs count=\"0\"/>"
        "<tableStyles count=\"0\" defaultTableStyle=\"TableStyleMedium2\" defaultPivotStyle=\"PivotStyleLight16\"/>"
        "</styleSheet>");
}

class XlsxPackage final
{
public:
    XlsxPackage(const QString& filePath, const QVector<WorkbookSheet>& sheets)
        : mZip(filePath)
        , mSheets(sheets)
    {
    }

    bool open(QString* errorMessage)
    {
        if (!mZip.open(errorMessage))
            return false;

        return addPackageMetadata(errorMessage);
    }

    bool addWorksheet(int sheetIndex,
                      const QByteArray& worksheetXml,
                      QString* errorMessage)
    {
        if (sheetIndex < 0 || sheetIndex >= mSheets.size())
        {
            setError(errorMessage, QStringLiteral("Invalid worksheet index during export."));
            return false;
        }
        return mZip.addFile(mSheets.at(sheetIndex).archivePath,
                            worksheetXml,
                            errorMessage);
    }

    bool finish(QString* errorMessage)
    {
        return mZip.finish(errorMessage);
    }

private:
    bool addPackageMetadata(QString* errorMessage)
    {
        QByteArray contentTypes = QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
            "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
            "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
            "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
            "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
            "<Override PartName=\"/docProps/core.xml\" ContentType=\"application/vnd.openxmlformats-package.core-properties+xml\"/>"
            "<Override PartName=\"/docProps/app.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.extended-properties+xml\"/>");
        for (int index = 0; index < mSheets.size(); ++index)
        {
            contentTypes += "<Override PartName=\"/xl/worksheets/sheet";
            contentTypes += QByteArray::number(index + 1);
            contentTypes += ".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>";
        }
        contentTypes += "</Types>";

        const QByteArray rootRelationships = QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
            "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
            "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties\" Target=\"docProps/core.xml\"/>"
            "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/extended-properties\" Target=\"docProps/app.xml\"/>"
            "</Relationships>");

        QByteArray workbook = QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
            "<bookViews><workbookView xWindow=\"0\" yWindow=\"0\" windowWidth=\"24000\" windowHeight=\"14000\"/></bookViews><sheets>");
        for (int index = 0; index < mSheets.size(); ++index)
        {
            workbook += "<sheet name=\"";
            workbook += xmlEscaped(mSheets.at(index).name).toUtf8();
            workbook += "\" sheetId=\"";
            workbook += QByteArray::number(index + 1);
            workbook += "\" r:id=\"rId";
            workbook += QByteArray::number(index + 1);
            workbook += "\"/>";
        }
        workbook += "</sheets><calcPr calcId=\"191029\" fullCalcOnLoad=\"1\"/></workbook>";

        QByteArray workbookRelationships = QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
        for (int index = 0; index < mSheets.size(); ++index)
        {
            workbookRelationships += "<Relationship Id=\"rId";
            workbookRelationships += QByteArray::number(index + 1);
            workbookRelationships += "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet";
            workbookRelationships += QByteArray::number(index + 1);
            workbookRelationships += ".xml\"/>";
        }
        workbookRelationships += "<Relationship Id=\"rId";
        workbookRelationships += QByteArray::number(mSheets.size() + 1);
        workbookRelationships += "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>";
        workbookRelationships += "</Relationships>";

        const QString createdUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        QByteArray coreProperties = QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:dcterms=\"http://purl.org/dc/terms/\" xmlns:dcmitype=\"http://purl.org/dc/dcmitype/\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\">"
            "<dc:creator>ChronoPulse</dc:creator><cp:lastModifiedBy>ChronoPulse</cp:lastModifiedBy><dc:title>ChronoPulse Watch Records Export</dc:title><dcterms:created xsi:type=\"dcterms:W3CDTF\">");
        coreProperties += xmlEscaped(createdUtc).toUtf8();
        coreProperties += "</dcterms:created><dcterms:modified xsi:type=\"dcterms:W3CDTF\">";
        coreProperties += xmlEscaped(createdUtc).toUtf8();
        coreProperties += "</dcterms:modified></cp:coreProperties>";

        QByteArray appProperties = QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\" xmlns:vt=\"http://schemas.openxmlformats.org/officeDocument/2006/docPropsVTypes\">"
            "<Application>ChronoPulse</Application><DocSecurity>0</DocSecurity><ScaleCrop>false</ScaleCrop>"
            "<HeadingPairs><vt:vector size=\"2\" baseType=\"variant\"><vt:variant><vt:lpstr>Worksheets</vt:lpstr></vt:variant><vt:variant><vt:i4>");
        appProperties += QByteArray::number(mSheets.size());
        appProperties += "</vt:i4></vt:variant></vt:vector></HeadingPairs><TitlesOfParts><vt:vector size=\"";
        appProperties += QByteArray::number(mSheets.size());
        appProperties += "\" baseType=\"lpstr\">";
        for (const WorkbookSheet& sheet : mSheets)
        {
            appProperties += "<vt:lpstr>";
            appProperties += xmlEscaped(sheet.name).toUtf8();
            appProperties += "</vt:lpstr>";
        }
        appProperties += "</vt:vector></TitlesOfParts><Company></Company><LinksUpToDate>false</LinksUpToDate><SharedDoc>false</SharedDoc><HyperlinksChanged>false</HyperlinksChanged><AppVersion>9.8</AppVersion></Properties>";

        return mZip.addFile(QStringLiteral("[Content_Types].xml"), contentTypes, errorMessage)
            && mZip.addFile(QStringLiteral("_rels/.rels"), rootRelationships, errorMessage)
            && mZip.addFile(QStringLiteral("docProps/core.xml"), coreProperties, errorMessage)
            && mZip.addFile(QStringLiteral("docProps/app.xml"), appProperties, errorMessage)
            && mZip.addFile(QStringLiteral("xl/workbook.xml"), workbook, errorMessage)
            && mZip.addFile(QStringLiteral("xl/_rels/workbook.xml.rels"), workbookRelationships, errorMessage)
            && mZip.addFile(QStringLiteral("xl/styles.xml"), stylesXml(), errorMessage);
    }

    SimpleZipWriter mZip;
    QVector<WorkbookSheet> mSheets;
};

struct RateBounds
{
    bool valid = false;
    double minimum = 0.0;
    double maximum = 0.0;

    void add(double value)
    {
        if (!std::isfinite(value))
            return;
        if (!valid)
        {
            valid = true;
            minimum = value;
            maximum = value;
            return;
        }
        minimum = std::min(minimum, value);
        maximum = std::max(maximum, value);
    }
};

struct ExportWatchData
{
    WatchRecord record;
    QVector<WatchPositionSummary> summaries;
    QVector<WatchPositionStatistics> statistics;
    QMap<QString, RateBounds> rateBounds;
};

struct SummaryValues
{
    bool valid = false;
    int count = 0;
    double average = 0.0;
    double standardDeviation = 0.0;
    double delta = 0.0;
};

SummaryValues summarize(const QVector<double>& values)
{
    SummaryValues result;
    QVector<double> finiteValues;
    finiteValues.reserve(values.size());
    for (const double value : values)
    {
        if (std::isfinite(value))
            finiteValues.push_back(value);
    }
    if (finiteValues.isEmpty())
        return result;

    result.valid = true;
    result.count = finiteValues.size();
    for (const double value : std::as_const(finiteValues))
        result.average += value;
    result.average /= static_cast<double>(result.count);

    double squaredDifferenceSum = 0.0;
    for (const double value : std::as_const(finiteValues))
    {
        const double difference = value - result.average;
        squaredDifferenceSum += difference * difference;
    }
    result.standardDeviation = std::sqrt(
        squaredDifferenceSum / static_cast<double>(result.count));

    const auto bounds = std::minmax_element(finiteValues.cbegin(), finiteValues.cend());
    result.delta = *bounds.second - *bounds.first;
    return result;
}

const WatchPositionStatistics* findStatistics(
    const QVector<WatchPositionStatistics>& statistics,
    const QString& position)
{
    const QString wanted = position.trimmed().toUpper();
    const auto found = std::find_if(
        statistics.cbegin(), statistics.cend(),
        [&wanted](const WatchPositionStatistics& value)
        {
            return value.position.trimmed().toUpper() == wanted;
        });
    return found == statistics.cend() ? nullptr : &(*found);
}

QString watchIdentifier(qint64 id)
{
    return QStringLiteral("WATCH-%1").arg(id, 6, 10, QLatin1Char('0'));
}

QVector<Cell> headerRow(const QStringList& labels)
{
    QVector<Cell> cells;
    cells.reserve(labels.size());
    for (const QString& label : labels)
        cells.push_back(Cell::textCell(label, HeaderStyle));
    return cells;
}

bool loadWatchData(const WatchDatabase* database,
                   const QVector<WatchRecord>& records,
                   QVector<ExportWatchData>* watchData,
                   qint64* totalSampleCount,
                   QString* errorMessage)
{
    watchData->clear();
    watchData->reserve(records.size());
    *totalSampleCount = 0;

    for (const WatchRecord& record : records)
    {
        ExportWatchData data;
        data.record = record;

        QString error;
        data.summaries = database->positionSummaries(record.id, &error);
        if (!error.isEmpty())
        {
            setError(errorMessage,
                     QStringLiteral("Unable to load position summaries for %1: %2")
                         .arg(watchIdentifier(record.id), error));
            return false;
        }
        data.statistics = database->positionStatistics(record.id, &error);
        if (!error.isEmpty())
        {
            setError(errorMessage,
                     QStringLiteral("Unable to load position statistics for %1: %2")
                         .arg(watchIdentifier(record.id), error));
            return false;
        }

        for (const WatchPositionSummary& summary : std::as_const(data.summaries))
        {
            if (summary.sampleCount > 0)
                *totalSampleCount += summary.sampleCount;
        }
        watchData->push_back(std::move(data));
    }
    return true;
}

QVector<WorkbookSheet> makeWorkbookSheets(bool allWatches,
                                          int measurementSheetCount)
{
    QVector<WorkbookSheet> sheets;
    QStringList usedNames;
    const auto addSheet = [&sheets, &usedNames](const QString& requested)
    {
        WorkbookSheet sheet;
        sheet.name = safeSheetName(requested, usedNames);
        usedNames.push_back(sheet.name);
        sheet.archivePath = QStringLiteral("xl/worksheets/sheet%1.xml")
            .arg(sheets.size() + 1);
        sheets.push_back(sheet);
    };

    addSheet(allWatches ? QStringLiteral("Watch Records")
                        : QStringLiteral("Watch Information"));
    for (int index = 0; index < measurementSheetCount; ++index)
    {
        addSheet(index == 0
                     ? QStringLiteral("Measurement Data")
                     : QStringLiteral("Measurement Data %1").arg(index + 1));
    }
    addSheet(QStringLiteral("Position Summary"));
    addSheet(QStringLiteral("Overall Summary"));
    return sheets;
}

QByteArray activeWatchInformationSheet(
    const ExportWatchData& data,
    int positionMode,
    WatchAnalysis::PositionNomenclature nomenclature)
{
    WorksheetBuilder sheet({24.0, 62.0}, 0, 0);
    sheet.appendRow({Cell::textCell(QStringLiteral("ChronoPulse Watch Information"), TitleStyle)}, 24.0);
    sheet.addMerge(QStringLiteral("A1:B1"));

    const auto add = [&sheet](const QString& label,
                              const QString& value,
                              bool wrapped = false)
    {
        sheet.appendRow({Cell::textCell(label, LabelStyle),
                         Cell::textCell(value, wrapped ? WrappedTextStyle : TextStyle)});
    };

    add(QStringLiteral("Exported UTC"), isoUtc(QDateTime::currentDateTimeUtc()));
    add(QStringLiteral("Record ID"), watchIdentifier(data.record.id));
    add(QStringLiteral("Owner"), data.record.ownerName);
    add(QStringLiteral("Owner ID"), QStringLiteral("OWNER-%1")
            .arg(data.record.ownerId, 6, 10, QLatin1Char('0')));
    add(QStringLiteral("Record Date"), data.record.recordDate.toString(Qt::ISODate));
    add(QStringLiteral("Brand"), data.record.brand);
    add(QStringLiteral("Series"), data.record.series);
    add(QStringLiteral("Watch Type"), data.record.type);
    add(QStringLiteral("Movement Type"), movementTypeText(data.record.movementType));
    const WatchToleranceProfile toleranceProfile = WatchTolerances::resolvedProfile(
        data.record.type, data.record.customToleranceProfile);
    if (WatchTolerances::isCustomWatchType(data.record.type)
        && toleranceProfile.valid)
    {
        add(QStringLiteral("Custom Rate Error Range"),
            QStringLiteral("%1 to %2 s/day")
                .arg(toleranceProfile.minimumRateSecondsPerDay, 0, 'f', 2)
                .arg(toleranceProfile.maximumRateSecondsPerDay, 0, 'f', 2));
        add(QStringLiteral("Custom Maximum Beat Error"),
            QStringLiteral("%1 ms")
                .arg(toleranceProfile.maximumBeatErrorMilliseconds, 0, 'f', 3));
        add(QStringLiteral("Custom Horizontal Amplitude Range"),
            QStringLiteral("%1 to %2 deg")
                .arg(toleranceProfile.minimumHorizontalAmplitudeDegrees, 0, 'f', 1)
                .arg(toleranceProfile.maximumHorizontalAmplitudeDegrees, 0, 'f', 1));
        add(QStringLiteral("Custom Vertical Amplitude Range"),
            QStringLiteral("%1 to %2 deg")
                .arg(toleranceProfile.minimumVerticalAmplitudeDegrees, 0, 'f', 1)
                .arg(toleranceProfile.maximumVerticalAmplitudeDegrees, 0, 'f', 1));
    }
    add(QStringLiteral("Caliber"), data.record.caliber);
    add(QStringLiteral("Reference"), data.record.reference);
    add(QStringLiteral("Serial Number"), data.record.serialNumber);
    add(QStringLiteral("Notes"), data.record.notes, true);
    add(QStringLiteral("Created UTC"), isoUtc(data.record.createdUtc));
    add(QStringLiteral("Updated UTC"), isoUtc(data.record.updatedUtc));
    add(QStringLiteral("Last Test UTC"), isoUtc(data.record.lastTestUtc));
    add(QStringLiteral("Position Set Used for Summary"),
        QStringLiteral("%1-position").arg(positionMode));
    add(QStringLiteral("Position Labels"),
        nomenclature == WatchAnalysis::PositionNomenclature::Dial
            ? QStringLiteral("Dial Positions")
            : QStringLiteral("Crown Positions"));
    return sheet.finish();
}

QByteArray allWatchRecordsSheet(const QVector<ExportWatchData>& watchData)
{
    WorksheetBuilder sheet(
        {14.0, 24.0, 14.0, 14.0, 16.0, 18.0, 16.0, 16.0,
         16.0, 16.0, 18.0, 18.0, 18.0, 18.0, 18.0,
         16.0, 18.0, 18.0, 22.0, 42.0, 24.0, 24.0, 24.0},
        1,
        23);
    sheet.appendRow(headerRow({
        QStringLiteral("Watch ID"), QStringLiteral("Owner"),
        QStringLiteral("Owner ID"), QStringLiteral("Record Date"),
        QStringLiteral("Brand"), QStringLiteral("Series"),
        QStringLiteral("Watch Type"), QStringLiteral("Movement Type"),
        QStringLiteral("Custom Rate Min (s/day)"),
        QStringLiteral("Custom Rate Max (s/day)"),
        QStringLiteral("Custom Beat Error Max (ms)"),
        QStringLiteral("Custom Horizontal Amplitude Min (deg)"),
        QStringLiteral("Custom Horizontal Amplitude Max (deg)"),
        QStringLiteral("Custom Vertical Amplitude Min (deg)"),
        QStringLiteral("Custom Vertical Amplitude Max (deg)"),
        QStringLiteral("Caliber"), QStringLiteral("Reference"),
        QStringLiteral("Serial Number"), QStringLiteral("Last Test UTC"),
        QStringLiteral("Notes"), QStringLiteral("Created UTC"),
        QStringLiteral("Updated UTC"), QStringLiteral("Exported UTC")}), 42.0);

    const QString exported = isoUtc(QDateTime::currentDateTimeUtc());
    for (const ExportWatchData& data : watchData)
    {
        const WatchToleranceProfile customProfile = WatchTolerances::resolvedProfile(
            data.record.type, data.record.customToleranceProfile);
        const bool haveCustomProfile = WatchTolerances::isCustomWatchType(
            data.record.type) && customProfile.valid;
        const auto customNumber = [haveCustomProfile](double value, int style)
        {
            return haveCustomProfile ? Cell::numberCell(value, style) : Cell::empty();
        };

        sheet.appendRow({
            Cell::textCell(watchIdentifier(data.record.id)),
            Cell::textCell(data.record.ownerName),
            Cell::textCell(QStringLiteral("OWNER-%1")
                .arg(data.record.ownerId, 6, 10, QLatin1Char('0'))),
            Cell::textCell(data.record.recordDate.toString(Qt::ISODate)),
            Cell::textCell(data.record.brand),
            Cell::textCell(data.record.series),
            Cell::textCell(data.record.type),
            Cell::textCell(movementTypeText(data.record.movementType)),
            customNumber(customProfile.minimumRateSecondsPerDay, DecimalThreeStyle),
            customNumber(customProfile.maximumRateSecondsPerDay, DecimalThreeStyle),
            customNumber(customProfile.maximumBeatErrorMilliseconds, DecimalThreeStyle),
            customNumber(customProfile.minimumHorizontalAmplitudeDegrees, DecimalOneStyle),
            customNumber(customProfile.maximumHorizontalAmplitudeDegrees, DecimalOneStyle),
            customNumber(customProfile.minimumVerticalAmplitudeDegrees, DecimalOneStyle),
            customNumber(customProfile.maximumVerticalAmplitudeDegrees, DecimalOneStyle),
            Cell::textCell(data.record.caliber),
            Cell::textCell(data.record.reference),
            Cell::textCell(data.record.serialNumber),
            Cell::textCell(isoUtc(data.record.lastTestUtc)),
            Cell::textCell(data.record.notes, WrappedTextStyle),
            Cell::textCell(isoUtc(data.record.createdUtc)),
            Cell::textCell(isoUtc(data.record.updatedUtc)),
            Cell::textCell(exported)
        });
    }
    return sheet.finish();
}

QVector<double> measurementWidths(bool allWatches)
{
    if (allWatches)
    {
        return {14.0, 24.0, 16.0, 18.0, 12.0, 17.0, 25.0,
                18.0, 17.0, 17.0};
    }
    return {12.0, 17.0, 25.0, 18.0, 17.0, 17.0};
}

QStringList measurementHeaders(bool allWatches)
{
    if (allWatches)
    {
        return {QStringLiteral("Watch ID"), QStringLiteral("Owner"),
                QStringLiteral("Brand"), QStringLiteral("Reference"),
                QStringLiteral("Position"), QStringLiteral("Elapsed Time (s)"),
                QStringLiteral("Recorded UTC"), QStringLiteral("Rate Error (s/day)"),
                QStringLiteral("Beat Error (ms)"), QStringLiteral("Amplitude (deg)")};
    }
    return {QStringLiteral("Position"), QStringLiteral("Elapsed Time (s)"),
            QStringLiteral("Recorded UTC"), QStringLiteral("Rate Error (s/day)"),
            QStringLiteral("Beat Error (ms)"), QStringLiteral("Amplitude (deg)")};
}

bool writeMeasurementSheets(
    XlsxPackage* package,
    int firstSheetIndex,
    int expectedSheetCount,
    bool allWatches,
    const WatchDatabase* database,
    QVector<ExportWatchData>* watchData,
    WatchAnalysis::PositionNomenclature nomenclature,
    QString* errorMessage)
{
    int currentSheet = 0;
    int rowsOnCurrentSheet = 0;
    std::unique_ptr<WorksheetBuilder> sheet(new WorksheetBuilder(
        measurementWidths(allWatches), 1,
        static_cast<int>(measurementHeaders(allWatches).size())));
    sheet->appendRow(headerRow(measurementHeaders(allWatches)), 30.0);

    const auto flush = [&]() -> bool
    {
        if (currentSheet >= expectedSheetCount)
        {
            setError(errorMessage,
                     QStringLiteral("Measurement data changed during export. Please try again."));
            return false;
        }
        if (!package->addWorksheet(firstSheetIndex + currentSheet,
                                   sheet->finish(),
                                   errorMessage))
        {
            return false;
        }
        ++currentSheet;
        rowsOnCurrentSheet = 0;
        return true;
    };

    for (ExportWatchData& data : *watchData)
    {
        QString error;
        const QVector<WatchPositionTraceSample> samples =
            database->allMeasurementSamples(data.record.id, &error, 0);
        if (!error.isEmpty())
        {
            setError(errorMessage,
                     QStringLiteral("Unable to load measurement data for %1: %2")
                         .arg(watchIdentifier(data.record.id), error));
            return false;
        }

        for (const WatchPositionTraceSample& sample : samples)
        {
            if (rowsOnCurrentSheet >= kMaximumMeasurementRowsPerSheet)
            {
                if (!flush())
                    return false;
                sheet.reset(new WorksheetBuilder(
                    measurementWidths(allWatches), 1,
                    static_cast<int>(measurementHeaders(allWatches).size())));
                sheet->appendRow(headerRow(measurementHeaders(allWatches)), 30.0);
            }

            data.rateBounds[sample.position.trimmed().toUpper()].add(
                sample.rateSecondsPerDay);

            QVector<Cell> row;
            if (allWatches)
            {
                row = {
                    Cell::textCell(watchIdentifier(data.record.id)),
                    Cell::textCell(data.record.ownerName),
                    Cell::textCell(data.record.brand),
                    Cell::textCell(data.record.reference),
                    Cell::textCell(WatchAnalysis::shortPositionName(
                        sample.position, nomenclature)),
                    Cell::numberCell(sample.elapsedMilliseconds / 1000.0,
                                     DecimalThreeStyle),
                    Cell::textCell(isoUtc(sample.recordedAtUtc)),
                    Cell::numberCell(sample.rateSecondsPerDay, DecimalOneStyle),
                    Cell::numberCell(sample.beatErrorMilliseconds, DecimalThreeStyle),
                    Cell::numberCell(sample.amplitudeDegrees, DecimalOneStyle)
                };
            }
            else
            {
                row = {
                    Cell::textCell(WatchAnalysis::shortPositionName(
                        sample.position, nomenclature)),
                    Cell::numberCell(sample.elapsedMilliseconds / 1000.0,
                                     DecimalThreeStyle),
                    Cell::textCell(isoUtc(sample.recordedAtUtc)),
                    Cell::numberCell(sample.rateSecondsPerDay, DecimalOneStyle),
                    Cell::numberCell(sample.beatErrorMilliseconds, DecimalThreeStyle),
                    Cell::numberCell(sample.amplitudeDegrees, DecimalOneStyle)
                };
            }
            sheet->appendRow(row);
            ++rowsOnCurrentSheet;
        }
    }

    if (!flush())
        return false;

    // A sample count is read before the export begins so the workbook can list
    // all worksheet relationships up front. If a record has no samples, or a
    // database count was reduced concurrently, emit the remaining declared
    // measurement worksheets with headers only so the package stays valid.
    while (currentSheet < expectedSheetCount)
    {
        WorksheetBuilder emptySheet(
            measurementWidths(allWatches), 1,
            static_cast<int>(measurementHeaders(allWatches).size()));
        emptySheet.appendRow(headerRow(measurementHeaders(allWatches)), 30.0);
        if (!package->addWorksheet(firstSheetIndex + currentSheet,
                                   emptySheet.finish(), errorMessage))
        {
            return false;
        }
        ++currentSheet;
    }
    return true;
}

QByteArray positionSummarySheet(
    const QVector<ExportWatchData>& watchData,
    bool allWatches,
    WatchAnalysis::PositionNomenclature nomenclature)
{
    const QVector<double> widths = allWatches
        ? QVector<double>{14.0, 24.0, 16.0, 18.0, 12.0, 16.0, 14.0, 25.0,
                          19.0, 17.0, 17.0, 19.0, 19.0}
        : QVector<double>{12.0, 16.0, 14.0, 25.0, 19.0, 17.0, 17.0, 19.0, 19.0};
    const QStringList headers = allWatches
        ? QStringList{QStringLiteral("Watch ID"), QStringLiteral("Owner"),
                      QStringLiteral("Brand"), QStringLiteral("Reference"),
                      QStringLiteral("Position"), QStringLiteral("Duration (s)"),
                      QStringLiteral("Samples"), QStringLiteral("Last Test UTC"),
                      QStringLiteral("Average Rate (s/day)"),
                      QStringLiteral("Minimum Rate (s/day)"),
                      QStringLiteral("Maximum Rate (s/day)"),
                      QStringLiteral("Average Beat Error (ms)"),
                      QStringLiteral("Average Amplitude (deg)")}
        : QStringList{QStringLiteral("Position"), QStringLiteral("Duration (s)"),
                      QStringLiteral("Samples"), QStringLiteral("Last Test UTC"),
                      QStringLiteral("Average Rate (s/day)"),
                      QStringLiteral("Minimum Rate (s/day)"),
                      QStringLiteral("Maximum Rate (s/day)"),
                      QStringLiteral("Average Beat Error (ms)"),
                      QStringLiteral("Average Amplitude (deg)")};

    WorksheetBuilder sheet(widths, 1, static_cast<int>(headers.size()));
    sheet.appendRow(headerRow(headers), 30.0);

    for (const ExportWatchData& data : watchData)
    {
        for (const WatchPositionSummary& summary : data.summaries)
        {
            const WatchPositionStatistics* statistics =
                findStatistics(data.statistics, summary.position);
            const RateBounds bounds = data.rateBounds.value(
                summary.position.trimmed().toUpper());

            QVector<Cell> row;
            if (allWatches)
            {
                row = {Cell::textCell(watchIdentifier(data.record.id)),
                       Cell::textCell(data.record.ownerName),
                       Cell::textCell(data.record.brand),
                       Cell::textCell(data.record.reference)};
            }
            row.push_back(Cell::textCell(WatchAnalysis::shortPositionName(
                summary.position, nomenclature)));
            row.push_back(Cell::numberCell(summary.durationMilliseconds / 1000.0,
                                           DecimalThreeStyle));
            row.push_back(Cell::numberCell(summary.sampleCount, IntegerStyle));
            row.push_back(Cell::textCell(isoUtc(summary.lastTestUtc)));
            row.push_back(statistics
                ? Cell::numberCell(statistics->averageRateSecondsPerDay, DecimalOneStyle)
                : Cell::empty());
            row.push_back(bounds.valid
                ? Cell::numberCell(bounds.minimum, DecimalOneStyle)
                : Cell::empty());
            row.push_back(bounds.valid
                ? Cell::numberCell(bounds.maximum, DecimalOneStyle)
                : Cell::empty());
            row.push_back(statistics
                ? Cell::numberCell(statistics->averageBeatErrorMilliseconds,
                                   DecimalThreeStyle)
                : Cell::empty());
            row.push_back(statistics
                ? Cell::numberCell(statistics->averageAmplitudeDegrees,
                                   DecimalOneStyle)
                : Cell::empty());
            sheet.appendRow(row);
        }
    }
    return sheet.finish();
}

struct OverallMetric
{
    QString name;
    bool rateValid = false;
    double rate = 0.0;
    bool beatValid = false;
    double beat = 0.0;
    bool amplitudeValid = false;
    double amplitude = 0.0;
};

QVector<OverallMetric> overallMetrics(
    const ExportWatchData& data,
    int positionMode,
    WatchAnalysis::PositionNomenclature nomenclature)
{
    const WatchAnalysis::PositionSetDefinition& positionSet =
        WatchAnalysis::positionSetDefinition(positionMode);
    const QStringList includedPositions = positionSet.positions;

    QVector<double> rates;
    QVector<double> beats;
    QVector<double> amplitudes;
    QVector<double> horizontalRates;
    QVector<double> horizontalBeats;
    QVector<double> horizontalAmplitudes;
    QVector<double> verticalRates;
    QVector<double> verticalBeats;
    QVector<double> verticalAmplitudes;

    for (const QString& position : includedPositions)
    {
        const WatchPositionStatistics* value = findStatistics(data.statistics, position);
        if (!value || value->sampleCount <= 0)
            continue;

        rates.push_back(value->averageRateSecondsPerDay);
        beats.push_back(value->averageBeatErrorMilliseconds);
        amplitudes.push_back(value->averageAmplitudeDegrees);
        const bool horizontal = positionSet.horizontalPositions.contains(
            position, Qt::CaseInsensitive);
        if (horizontal)
        {
            horizontalRates.push_back(value->averageRateSecondsPerDay);
            horizontalBeats.push_back(value->averageBeatErrorMilliseconds);
            horizontalAmplitudes.push_back(value->averageAmplitudeDegrees);
        }
        else
        {
            verticalRates.push_back(value->averageRateSecondsPerDay);
            verticalBeats.push_back(value->averageBeatErrorMilliseconds);
            verticalAmplitudes.push_back(value->averageAmplitudeDegrees);
        }
    }

    const SummaryValues rate = summarize(rates);
    const SummaryValues beat = summarize(beats);
    const SummaryValues amplitude = summarize(amplitudes);
    const SummaryValues hRate = summarize(horizontalRates);
    const SummaryValues hBeat = summarize(horizontalBeats);
    const SummaryValues hAmplitude = summarize(horizontalAmplitudes);
    const SummaryValues vRate = summarize(verticalRates);
    const SummaryValues vBeat = summarize(verticalBeats);
    const SummaryValues vAmplitude = summarize(verticalAmplitudes);

    QVector<OverallMetric> metrics;
    metrics.reserve(10);
    metrics.push_back({QStringLiteral("StdDev"),
                       rate.valid, rate.standardDeviation,
                       beat.valid, beat.standardDeviation,
                       amplitude.valid, amplitude.standardDeviation});
    metrics.push_back({QStringLiteral("Overall Average"),
                       rate.valid, rate.average,
                       beat.valid, beat.average,
                       amplitude.valid, amplitude.average});
    metrics.push_back({QStringLiteral("AvgH"),
                       hRate.valid, hRate.average,
                       hBeat.valid, hBeat.average,
                       hAmplitude.valid, hAmplitude.average});
    metrics.push_back({QStringLiteral("AvgV"),
                       vRate.valid, vRate.average,
                       vBeat.valid, vBeat.average,
                       vAmplitude.valid, vAmplitude.average});
    metrics.push_back({QStringLiteral("DeltaH (MaxH - MinH)"),
                       hRate.valid && hRate.count >= 2, hRate.delta,
                       hBeat.valid && hBeat.count >= 2, hBeat.delta,
                       hAmplitude.valid && hAmplitude.count >= 2, hAmplitude.delta});
    metrics.push_back({QStringLiteral("DeltaV (MaxV - MinV)"),
                       vRate.valid && vRate.count >= 2, vRate.delta,
                       vBeat.valid && vBeat.count >= 2, vBeat.delta,
                       vAmplitude.valid && vAmplitude.count >= 2, vAmplitude.delta});
    // DeltaPeak is the full positional range (max - min) across every measured
    // position in the active set, calculated independently for each quantity.
    metrics.push_back({QStringLiteral("DeltaPeak"),
                       rate.valid && rate.count >= 2, rate.delta,
                       beat.valid && beat.count >= 2, beat.delta,
                       amplitude.valid && amplitude.count >= 2, amplitude.delta});
    metrics.push_back({QStringLiteral("AvgV - AvgH"),
                       vRate.valid && hRate.valid, vRate.average - hRate.average,
                       vBeat.valid && hBeat.valid, vBeat.average - hBeat.average,
                       vAmplitude.valid && hAmplitude.valid,
                       vAmplitude.average - hAmplitude.average});

    const WatchPositionStatistics* cl = findStatistics(data.statistics, QStringLiteral("CL"));
    const WatchPositionStatistics* cu = findStatistics(data.statistics, QStringLiteral("CU"));
    OverallMetric deltaRate;
    deltaRate.name = WatchAnalysis::deltaRateLabel(nomenclature);
    deltaRate.rateValid =
        includedPositions.contains(QStringLiteral("CL"))
        && includedPositions.contains(QStringLiteral("CU"))
        && cl && cu;
    if (deltaRate.rateValid)
        deltaRate.rate = cl->averageRateSecondsPerDay - cu->averageRateSecondsPerDay;
    metrics.push_back(deltaRate);

    WatchAnalysis::DvmPhiResult dvmPhi;
    if (positionSet.supportsDvmPhi)
        dvmPhi = WatchAnalysis::calculateDvmPhi(data.statistics);
    OverallMetric dvm;
    dvm.name = QStringLiteral("DVm / Φ");
    dvm.rateValid = dvmPhi.valid;
    dvm.rate = dvmPhi.dvmSecondsPerDay;
    dvm.amplitudeValid = dvmPhi.phiValid;
    dvm.amplitude = dvmPhi.phiDegrees;
    metrics.push_back(dvm);
    return metrics;
}

QByteArray overallSummarySheet(
    const QVector<ExportWatchData>& watchData,
    bool allWatches,
    int positionMode,
    WatchAnalysis::PositionNomenclature nomenclature)
{
    const QVector<double> widths = allWatches
        ? QVector<double>{14.0, 24.0, 16.0, 18.0, 16.0, 30.0, 20.0, 20.0, 22.0}
        : QVector<double>{30.0, 20.0, 20.0, 22.0};
    const QStringList headers = allWatches
        ? QStringList{QStringLiteral("Watch ID"), QStringLiteral("Owner"),
                      QStringLiteral("Brand"), QStringLiteral("Reference"),
                      QStringLiteral("Position Mode"), QStringLiteral("Metric"),
                      QStringLiteral("Rate Error (s/day)"),
                      QStringLiteral("Beat Error (ms)"),
                      QStringLiteral("Amplitude (deg) / Φ (deg)")}
        : QStringList{QStringLiteral("Metric"),
                      QStringLiteral("Rate Error (s/day)"),
                      QStringLiteral("Beat Error (ms)"),
                      QStringLiteral("Amplitude (deg) / Φ (deg)")};

    WorksheetBuilder sheet(widths, 1, static_cast<int>(headers.size()));
    sheet.appendRow(headerRow(headers), 30.0);

    for (const ExportWatchData& data : watchData)
    {
        const QVector<OverallMetric> metrics = overallMetrics(data, positionMode, nomenclature);
        for (const OverallMetric& metric : metrics)
        {
            QVector<Cell> row;
            if (allWatches)
            {
                row = {Cell::textCell(watchIdentifier(data.record.id)),
                       Cell::textCell(data.record.ownerName),
                       Cell::textCell(data.record.brand),
                       Cell::textCell(data.record.reference),
                       Cell::textCell(QStringLiteral("%1-position").arg(positionMode))};
            }
            row.push_back(Cell::textCell(metric.name, LabelStyle));
            row.push_back(metric.rateValid
                ? Cell::numberCell(metric.rate, DecimalOneStyle)
                : Cell::empty());
            row.push_back(metric.beatValid
                ? Cell::numberCell(metric.beat, DecimalThreeStyle)
                : Cell::empty());
            row.push_back(metric.amplitudeValid
                ? Cell::numberCell(metric.amplitude, DecimalOneStyle)
                : Cell::empty());
            sheet.appendRow(row);
        }
    }
    return sheet.finish();
}

bool exportWorkbook(const WatchDatabase* database,
                    QVector<WatchRecord> records,
                    bool allWatches,
                    const QString& filePath,
                    QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (!database || !database->isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return false;
    }
    if (filePath.trimmed().isEmpty())
    {
        setError(errorMessage, QStringLiteral("No spreadsheet filename was selected."));
        return false;
    }
    if (records.isEmpty() && !allWatches)
    {
        setError(errorMessage, QStringLiteral("No active watch record is available to export."));
        return false;
    }

    QVector<ExportWatchData> watchData;
    qint64 totalSampleCount = 0;
    if (!loadWatchData(database, records, &watchData, &totalSampleCount, errorMessage))
        return false;

    const qint64 measurementSheetCount64 = qMax<qint64>(
        1, (totalSampleCount + kMaximumMeasurementRowsPerSheet - 1)
               / kMaximumMeasurementRowsPerSheet);
    if (measurementSheetCount64 > kMaximumExcelSheets - 3)
    {
        setError(errorMessage,
                 QStringLiteral("The selected records contain too many measurement samples for one XLSX workbook."));
        return false;
    }
    const int measurementSheetCount = static_cast<int>(measurementSheetCount64);
    const QVector<WorkbookSheet> sheets =
        makeWorkbookSheets(allWatches, measurementSheetCount);

    bool positionModeOk = false;
    const int storedPositionMode = database->applicationSetting(
        QStringLiteral("watch_position_set"), QStringLiteral("6"))
        .toInt(&positionModeOk);
    const int positionMode = positionModeOk
        ? WatchAnalysis::normalizePositionMode(storedPositionMode, 6)
        : 6;

    const WatchAnalysis::PositionNomenclature nomenclature =
        WatchAnalysis::positionNomenclatureFromDatabaseValue(
            database->applicationSetting(
                QStringLiteral("watch_position_nomenclature"),
                QStringLiteral("crown")),
            WatchAnalysis::PositionNomenclature::Crown);

    XlsxPackage package(filePath, sheets);
    if (!package.open(errorMessage))
        return false;

    if (!package.addWorksheet(
            0,
            allWatches ? allWatchRecordsSheet(watchData)
                       : activeWatchInformationSheet(
                             watchData.constFirst(), positionMode, nomenclature),
            errorMessage))
    {
        return false;
    }

    if (!writeMeasurementSheets(&package,
                                1,
                                measurementSheetCount,
                                allWatches,
                                database,
                                &watchData,
                                nomenclature,
                                errorMessage))
    {
        return false;
    }

    const int positionSummaryIndex = 1 + measurementSheetCount;
    const int overallSummaryIndex = positionSummaryIndex + 1;
    if (!package.addWorksheet(positionSummaryIndex,
                              positionSummarySheet(watchData, allWatches, nomenclature),
                              errorMessage)
        || !package.addWorksheet(overallSummaryIndex,
                                 overallSummarySheet(
                                     watchData, allWatches, positionMode, nomenclature),
                                 errorMessage))
    {
        return false;
    }

    return package.finish(errorMessage);
}
} // namespace

bool WatchRecordsSpreadsheetExporter::exportActiveWatch(
    const WatchDatabase* database,
    qint64 watchId,
    const QString& filePath,
    QString* errorMessage)
{
    if (!database || !database->isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return false;
    }

    WatchRecord record;
    QString error;
    if (!database->watchById(watchId, &record, &error))
    {
        setError(errorMessage,
                 error.isEmpty()
                     ? QStringLiteral("The selected watch record could not be loaded.")
                     : error);
        return false;
    }
    return exportWorkbook(database, {record}, false, filePath, errorMessage);
}

bool WatchRecordsSpreadsheetExporter::exportAllWatches(
    const WatchDatabase* database,
    const QString& filePath,
    QString* errorMessage)
{
    if (!database || !database->isOpen())
    {
        setError(errorMessage, QStringLiteral("The watch database is not open."));
        return false;
    }

    QString error;
    const QVector<WatchRecord> records = database->searchWatches(
        QString(), -1, QString(), &error);
    if (!error.isEmpty())
    {
        setError(errorMessage, error);
        return false;
    }
    return exportWorkbook(database, records, true, filePath, errorMessage);
}
