/*
** flageditor.cpp
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 2025-2026 UZDoom Maintainers and Contributors
**
** SPDX-License-Identifier: GPL-3.0-or-later
**
**---------------------------------------------------------------------------
**
*/

#include "flageditor.h"
#include "custom/theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QTabWidget>
#include <QVBoxLayout>

namespace
{
	uint32_t parseUIntText(const QString& text, bool* okOut = nullptr)
	{
		const QString trimmed = text.trimmed();
		if (trimmed.isEmpty())
		{
			if (okOut) *okOut = true;
			return 0;
		}
		bool ok = false;
		uint32_t val = 0;
		if (trimmed.startsWith("0x", Qt::CaseInsensitive))
			val = trimmed.mid(2).toUInt(&ok, 16);
		else if (trimmed.startsWith('-'))
			val = static_cast<uint32_t>(trimmed.toInt(&ok, 10));
		else
			val = trimmed.toUInt(&ok, 10);
		if (okOut) *okOut = ok;
		return val;
	}

	QLineEdit* makeUIntEdit(QWidget* parent)
	{
		QLineEdit* edit = new QLineEdit(parent);
		edit->setPlaceholderText("0");
		edit->setMaximumWidth(120);
		edit->setValidator(new QRegularExpressionValidator(
			QRegularExpression("^(0[xX][0-9a-fA-F]{0,8}|-?[0-9]{0,10})$"), edit));
		return edit;
	}
}

FlagEditorDialog::FlagEditorDialog(const FlagValues& initial, QWidget* parent)
	: QDialog(parent), flagValues(initial)
{
	setWindowTitle(LStr("LAUNCHER_FLAG_EDITOR", "Flag Editor"));
	setMinimumSize(640, 620);
	resize(660, 700);

	QVBoxLayout* mainLayout = new QVBoxLayout(this);

	QHBoxLayout* topRow = new QHBoxLayout();
	editSearch = new QLineEdit(this);
	editSearch->setPlaceholderText(LStr("LAUNCHER_SEARCH_FLAGS", "Filter flags..."));
	editSearch->setClearButtonEnabled(true);
	connect(editSearch, &QLineEdit::textChanged, this, &FlagEditorDialog::onSearchTextChanged);
	topRow->addWidget(editSearch, 1);

	QPushButton* btnReset = new QPushButton(LStr("OPTMNU_DEFAULTS", "Reset to defaults"), this);
	connect(btnReset, &QPushButton::clicked, this, &FlagEditorDialog::onResetDefaults);
	topRow->addWidget(btnReset);
	mainLayout->addLayout(topRow);

	QHBoxLayout* applyRow = new QHBoxLayout();
	applyRow->setSpacing(16);
	chkApplyDM = new QCheckBox(LStr("LAUNCHER_APPLY_DMFLAGS", "Always apply DMFlags (even in Singleplayer)"), this);
	chkApplyDM->setChecked(flagValues.alwaysApplyDMFlags);
	connect(chkApplyDM, &QCheckBox::toggled, this, [this](bool on) { flagValues.alwaysApplyDMFlags = on; });

	chkApplyCompat = new QCheckBox(LStr("LAUNCHER_APPLY_COMPATFLAGS", "Always apply CompatFlags (Overrides WAD enforcement)"), this);
	chkApplyCompat->setChecked(flagValues.alwaysApplyCompatFlags);
	connect(chkApplyCompat, &QCheckBox::toggled, this, [this](bool on) { flagValues.alwaysApplyCompatFlags = on; });

	applyRow->addWidget(chkApplyDM);
	applyRow->addWidget(chkApplyCompat);
	applyRow->addStretch();
	mainLayout->addLayout(applyRow);

	tabs = new QTabWidget(this);

	auto makeScrollTab = [&](const QString& tabTitle, bool isCompat, const std::vector<FlagInfo>& defs)
	{
		QScrollArea* scroll = new QScrollArea(tabs);
		scroll->setWidgetResizable(true);
		QWidget* inner = new QWidget(scroll);
		QVBoxLayout* vbox = new QVBoxLayout(inner);
		vbox->setSpacing(4);
		populateCheckboxes(vbox, isCompat, defs);
		vbox->addStretch();
		scroll->setWidget(inner);
		tabs->addTab(scroll, tabTitle);
	};

	dmTabBaseTitle = LStr("GMPLYMNU_TITLE", "Gameplay Flags (DMFlags)");
	compatTabBaseTitle = LStr("CMPTMNU_TITLE", "Compatibility Flags");
	makeScrollTab(dmTabBaseTitle, false, getDMFlagsList());
	makeScrollTab(compatTabBaseTitle, true, getCompatFlagsList());
	mainLayout->addWidget(tabs, 1);

	QGridLayout* numGrid = new QGridLayout();
	editDm1 = makeUIntEdit(this);
	editDm2 = makeUIntEdit(this);
	editDm3 = makeUIntEdit(this);
	editCompat1 = makeUIntEdit(this);
	editCompat2 = makeUIntEdit(this);

	for (QLineEdit* ed : {editDm1, editDm2, editDm3, editCompat1, editCompat2})
	{
		connect(ed, &QLineEdit::textEdited, this, &FlagEditorDialog::onNumericFieldEdited);
		connect(ed, &QLineEdit::editingFinished, this, &FlagEditorDialog::syncNumericFromValues);
	}

	numGrid->addWidget(new QLabel("dmflags:", this), 0, 0);
	numGrid->addWidget(editDm1, 0, 1);
	numGrid->addWidget(new QLabel("dmflags2:", this), 1, 0);
	numGrid->addWidget(editDm2, 1, 1);
	numGrid->addWidget(new QLabel("dmflags3:", this), 2, 0);
	numGrid->addWidget(editDm3, 2, 1);

	numGrid->addWidget(new QLabel("compatflags:", this), 0, 2);
	numGrid->addWidget(editCompat1, 0, 3);
	numGrid->addWidget(new QLabel("compatflags2:", this), 1, 2);
	numGrid->addWidget(editCompat2, 1, 3);

	QHBoxLayout* bottomLayout = new QHBoxLayout();
	bottomLayout->addLayout(numGrid);
	bottomLayout->addStretch();

	QVBoxLayout* actionCol = new QVBoxLayout();
	actionCol->addStretch();
	QHBoxLayout* btns = new QHBoxLayout();
	QPushButton* btnCancel = new QPushButton(LStr("OPTVAL_CANCEL", "Cancel"), this);
	QPushButton* btnReturn = new QPushButton(LStr("TXT_OK", "OK"), this);
	btnReturn->setDefault(true);
	connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(btnReturn, &QPushButton::clicked, this, &QDialog::accept);
	btns->addWidget(btnCancel);
	btns->addWidget(btnReturn);
	actionCol->addLayout(btns);
	bottomLayout->addLayout(actionCol);

	mainLayout->addLayout(bottomLayout);

	syncCheckboxesFromValues();
	syncNumericFromValues();
}

uint32_t* FlagEditorDialog::targetRegister(bool isCompat, int setIdx)
{
	return const_cast<uint32_t*>(static_cast<const FlagEditorDialog*>(this)->targetRegister(isCompat, setIdx));
}

const uint32_t* FlagEditorDialog::targetRegister(bool isCompat, int setIdx) const
{
	if (isCompat)
		return (setIdx == 0) ? &flagValues.compatflags : &flagValues.compatflags2;
	if (setIdx == 0)
		return &flagValues.dmflags;
	if (setIdx == 1)
		return &flagValues.dmflags2;
	return &flagValues.dmflags3;
}

void FlagEditorDialog::populateCheckboxes(QVBoxLayout* container, bool isCompat, const std::vector<FlagInfo>& defs)
{
	int currentSet = -1;
	for (const FlagInfo& def : defs)
	{
		if (def.setIdx != currentSet)
		{
			currentSet = def.setIdx;
			QString headerText;
			if (isCompat)
				headerText = (currentSet == 0) ? "compatflags" : "compatflags2";
			else
				headerText = (currentSet == 0) ? "dmflags" : (currentSet == 1 ? "dmflags2" : "dmflags3");

			QLabel* section = new QLabel(headerText, this);
			QFont f = section->font();
			f.setBold(true);
			section->setFont(f);
			section->setContentsMargins(0, currentSet == 0 ? 2 : 10, 0, 2);
			container->addWidget(section);
			sections.push_back({section, {}});
		}

		if (!def.choices.empty())
		{
			QWidget* row = new QWidget(this);
			QHBoxLayout* rowLayout = new QHBoxLayout(row);
			rowLayout->setContentsMargins(0, 1, 0, 1);
			rowLayout->setSpacing(8);

			QLabel* lbl = new QLabel(ensureTrailingColon(def.label), row);
			QComboBox* combo = new QComboBox(row);
			combo->setMinimumWidth(110);
			combo->setFocusPolicy(Qt::StrongFocus);
			combo->installEventFilter(this);
			for (const FlagChoice& choice : def.choices)
				combo->addItem(choice.label, static_cast<unsigned int>(choice.bitVal));
			lbl->setToolTip(def.tooltip);
			combo->setToolTip(def.tooltip);
			row->setToolTip(def.tooltip);

			rowLayout->addWidget(lbl);
			rowLayout->addWidget(combo);
			rowLayout->addStretch(1);
			container->addWidget(row);

			const size_t idx = boundFlags.size();
			boundFlags.push_back({def, isCompat, row, nullptr, combo});
			sections.back().flagIndices.push_back(idx);

			connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, idx](int comboIdx)
			{
				if (updating || comboIdx < 0)
					return;

				const BoundFlag& bf = boundFlags[idx];
				const QVariant v = bf.combo->itemData(comboIdx);
				if (!v.isValid())
					return;
				const uint32_t selectedVal = static_cast<uint32_t>(v.toUInt());
				uint32_t* reg = targetRegister(bf.isCompat, bf.info.setIdx);
				*reg = (*reg & ~bf.info.bitMask) | (selectedVal & bf.info.bitMask);
				const int customIdx = bf.combo->findData(QVariant());
				if (customIdx >= 0 && customIdx != comboIdx)
				{
					updating = true;
					bf.combo->removeItem(customIdx);
					updating = false;
				}
				syncNumericFromValues();
			});
		}
		else
		{
			QCheckBox* chk = new QCheckBox(def.label, this);
			chk->setToolTip(def.tooltip);
			container->addWidget(chk);

			const size_t idx = boundFlags.size();
			boundFlags.push_back({def, isCompat, chk, chk, nullptr});
			sections.back().flagIndices.push_back(idx);

			connect(chk, &QCheckBox::toggled, this, [this, idx](bool checked)
			{
				if (updating)
					return;

				const BoundFlag& bf = boundFlags[idx];
				uint32_t* reg = targetRegister(bf.isCompat, bf.info.setIdx);
				const bool setBit = bf.info.invert ? !checked : checked;
				if (setBit)
					*reg |= bf.info.bitVal;
				else
					*reg &= ~bf.info.bitVal;
				syncNumericFromValues();
			});
		}
	}
}

void FlagEditorDialog::syncCheckboxesFromValues(int filterIsCompat, int filterSetIdx)
{
	updating = true;
	for (const BoundFlag& bf : boundFlags)
	{
		if (filterIsCompat >= 0 && (bf.isCompat ? 1 : 0) != filterIsCompat)
			continue;
		if (filterSetIdx >= 0 && bf.info.setIdx != filterSetIdx)
			continue;

		const uint32_t reg = *targetRegister(bf.isCompat, bf.info.setIdx);
		if (bf.combo)
		{
			const uint32_t masked = reg & bf.info.bitMask;
			int matchIdx = bf.combo->findData(static_cast<unsigned int>(masked));
			const int customIdx = bf.combo->findData(QVariant());
			if (matchIdx >= 0)
			{
				if (customIdx >= 0)
					bf.combo->removeItem(customIdx);
				matchIdx = bf.combo->findData(static_cast<unsigned int>(masked));
				bf.combo->setCurrentIndex(matchIdx);
			}
			else
			{
				int targetIdx = customIdx;
				if (targetIdx < 0)
				{
					bf.combo->addItem(LStr("OPTVAL_CUSTOM", "Custom"), QVariant());
					targetIdx = bf.combo->count() - 1;
				}
				bf.combo->setCurrentIndex(targetIdx);
			}
		}
		else if (bf.checkbox)
		{
			const bool isChecked = bf.info.invert ? ((reg & bf.info.bitVal) == 0) : ((reg & bf.info.bitVal) != 0);
			bf.checkbox->setChecked(isChecked);
		}
	}
	updating = false;
}

bool FlagEditorDialog::eventFilter(QObject* watched, QEvent* event)
{
	if (event && event->type() == QEvent::Wheel)
	{
		if (auto* combo = qobject_cast<QComboBox*>(watched))
		{
			if (QWidget* parentWidget = combo->parentWidget())
				QCoreApplication::sendEvent(parentWidget, event);
			return true;
		}
	}
	return QDialog::eventFilter(watched, event);
}

void FlagEditorDialog::accept()
{
	struct FieldEntry { QLineEdit* edit; uint32_t* dst; };
	const FieldEntry fields[] = {
		{editDm1, &flagValues.dmflags},
		{editDm2, &flagValues.dmflags2},
		{editDm3, &flagValues.dmflags3},
		{editCompat1, &flagValues.compatflags},
		{editCompat2, &flagValues.compatflags2},
	};
	for (const auto& f : fields)
	{
		bool ok = false;
		const uint32_t val = parseUIntText(f.edit->text(), &ok);
		if (!ok)
		{
			f.edit->setFocus();
			f.edit->selectAll();
			QMessageBox::warning(
				this,
				LStr("LAUNCHER_FLAG_EDITOR", "Flag Editor"),
				LStr("LAUNCHER_INVALID_FLAG_NUMBER", "Please enter a valid integer or hexadecimal (0x...) value for all flag fields."));
			return;
		}
		*f.dst = val;
	}
	QDialog::accept();
}

void FlagEditorDialog::syncNumericFromValues()
{
	updating = true;
	for (QLineEdit* ed : {editDm1, editDm2, editDm3, editCompat1, editCompat2})
		ed->setStyleSheet(QString());
	editDm1->setText(QString::number(flagValues.dmflags));
	editDm2->setText(QString::number(flagValues.dmflags2));
	editDm3->setText(QString::number(flagValues.dmflags3));
	editCompat1->setText(QString::number(flagValues.compatflags));
	editCompat2->setText(QString::number(flagValues.compatflags2));
	updating = false;
}

void FlagEditorDialog::onNumericFieldEdited()
{
	if (updating)
		return;

	const QColor errColor = getActiveLauncherTheme().palette.logErrorFg;
	const QString errStyle = QString("border: 1px solid %1;").arg(errColor.isValid() ? errColor.name() : QStringLiteral("#d94336"));

	auto applyField = [&](QLineEdit* edit, uint32_t& dst, int isCompat, int setIdx)
	{
		bool ok = false;
		const uint32_t val = parseUIntText(edit->text(), &ok);
		if (ok)
		{
			dst = val;
			edit->setStyleSheet(QString());
			syncCheckboxesFromValues(isCompat, setIdx);
		}
		else
		{
			edit->setStyleSheet(errStyle);
		}
	};

	QObject* src = sender();
	if (src == editDm1)
		applyField(editDm1, flagValues.dmflags, 0, 0);
	else if (src == editDm2)
		applyField(editDm2, flagValues.dmflags2, 0, 1);
	else if (src == editDm3)
		applyField(editDm3, flagValues.dmflags3, 0, 2);
	else if (src == editCompat1)
		applyField(editCompat1, flagValues.compatflags, 1, 0);
	else if (src == editCompat2)
		applyField(editCompat2, flagValues.compatflags2, 1, 1);
}

void FlagEditorDialog::onSearchTextChanged(const QString& text)
{
	const QString needle = text.trimmed();
	int dmMatches = 0;
	int compatMatches = 0;

	for (const FlagSection& section : sections)
	{
		bool anyVisible = false;
		for (const size_t idx : section.flagIndices)
		{
			const BoundFlag& bf = boundFlags[idx];
			bool match = needle.isEmpty() ||
				bf.info.label.contains(needle, Qt::CaseInsensitive) ||
				bf.info.tooltip.contains(needle, Qt::CaseInsensitive);
			if (!match)
			{
				for (const FlagChoice& choice : bf.info.choices)
				{
					if (choice.label.contains(needle, Qt::CaseInsensitive))
					{
						match = true;
						break;
					}
				}
			}
			if (bf.rowWidget)
				bf.rowWidget->setVisible(match);
			if (match)
			{
				anyVisible = true;
				if (bf.isCompat)
					++compatMatches;
				else
					++dmMatches;
			}
		}
		if (section.header)
			section.header->setVisible(anyVisible);
	}

	if (tabs && tabs->count() >= 2)
	{
		if (needle.isEmpty())
		{
			tabs->setTabText(0, dmTabBaseTitle);
			tabs->setTabText(1, compatTabBaseTitle);
		}
		else
		{
			tabs->setTabText(0, QString("%1 (%2)").arg(dmTabBaseTitle).arg(dmMatches));
			tabs->setTabText(1, QString("%1 (%2)").arg(compatTabBaseTitle).arg(compatMatches));
		}
	}
}

void FlagEditorDialog::onResetDefaults()
{
	const bool hasNonDefault = flagValues.alwaysApplyDMFlags
		|| flagValues.alwaysApplyCompatFlags
		|| flagValues.dmflags != 0 || flagValues.dmflags2 != 0 || flagValues.dmflags3 != 0
		|| flagValues.compatflags != 0 || flagValues.compatflags2 != 0;
	if (hasNonDefault)
	{
		const auto ans = QMessageBox::question(
			this,
			LStr("OPTMNU_DEFAULTS", "Reset to defaults"),
			LStr("LAUNCHER_RESET_FLAGS_CONFIRM", "Reset all Gameplay (DMFlags) and Compatibility flags to 0?"),
			QMessageBox::Yes | QMessageBox::No,
			QMessageBox::No);
		if (ans != QMessageBox::Yes)
			return;
	}

	flagValues.alwaysApplyDMFlags = false;
	flagValues.alwaysApplyCompatFlags = false;
	flagValues.dmflags = 0;
	flagValues.dmflags2 = 0;
	flagValues.dmflags3 = 0;
	flagValues.compatflags = 0;
	flagValues.compatflags2 = 0;
	if (chkApplyDM)
		chkApplyDM->setChecked(false);
	if (chkApplyCompat)
		chkApplyCompat->setChecked(false);
	syncCheckboxesFromValues();
	syncNumericFromValues();
}
