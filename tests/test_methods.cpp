// docs/METHODS.md (Help ▸ Methods and references): every reference cited in the text is in the list and every
// entry is cited, each with a DOI link where there is one.
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QtTest>

class TestMethods : public QObject {
    Q_OBJECT
private slots:
    void referencesComplete() {
        QFile f(QDir::cleanPath(QStringLiteral(TEST_DATA "/../../docs/METHODS.md")));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString md = QString::fromUtf8(f.readAll());
        const int refs = int(md.indexOf("## References"));
        QVERIFY(refs > 0);
        QSet<int> cited, listed;
        static const QRegularExpression cite(R"(\[(\d+(?:, \d+)*)\])");
        for (auto it = cite.globalMatch(md.left(refs)); it.hasNext();)
            for (const QString& n : it.next().captured(1).split(", ")) cited.insert(n.toInt());
        static const QRegularExpression entry(R"(^(\d+)\. )", QRegularExpression::MultilineOption);
        for (auto it = entry.globalMatch(md.mid(refs)); it.hasNext();) listed.insert(it.next().captured(1).toInt());
        QCOMPARE(cited, listed);
        QVERIFY(int(md.mid(refs).count("(https://doi.org/10.")) >= int(listed.size()) - 1);   // [4]: proceedings, no DOI
    }
};

QTEST_MAIN(TestMethods)
#include "test_methods.moc"
