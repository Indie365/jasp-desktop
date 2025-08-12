#include <cassert>
#include "filter.h"
#include "timers.h"
#include "qutils.h"
#include "dataset.h"
#include "dataenums.h"
#include "jsonutilities.h"
#include "databaseinterface.h"
#include "labelfiltergenerator.h"

Filter::Filter(DataSet * data)
	: DataSetBaseNode(dataSetBaseNodeType::filter, data), _data(data), _name(DEFAULT_FILTER_NAME)
{ 
	connect(this, &Filter::dataSetShouldRefresh, data, &DataSet::refresh);
}

Filter::Filter(DataSet * data, const std::string & name, bool createIfMissing)
	: DataSetBaseNode(dataSetBaseNodeType::filter), _data(data), _name(name)
{
	assert(_name != "");
	
	if(db().filterGetId(_name) > -1)	dbLoad();
	else if(createIfMissing)			dbCreate();
	else								throw std::runtime_error("Filter by name '" + _name + "' but it doesnt exist and createIfMissing=false!\nAre you sure this filter should exist?");
	
	connect(this, &Filter::dataSetShouldRefresh, data, &DataSet::refresh);
}

void Filter::dbCreate()
{
	assert(_id == -1);
	_id = db().filterInsert(_data->id(), _rFilter, _generatedFilter, _constructorJson, _constructorR, _name);
}

void Filter::dbUpdate()
{
	JASPTIMER_SCOPE(Filter::dbUpdate);

	assert(_id != -1);

	if(!_data->writeBatchedToDB())
	{
		db().transactionWriteBegin();
		db().filterUpdate(_id, _rFilter, _generatedFilter, _constructorJson, _constructorR, _name, _invalidated);

		incRevision();
		db().transactionWriteEnd();
	}
}

void Filter::dbUpdateErrorMsg()
{
	assert(_id != -1);
	
	if(!_data->writeBatchedToDB())
	{
		auto oldError = _errorMsg;
		db().transactionWriteBegin();
		db().filterUpdateErrorMsg(_id, _errorMsg);
		if(oldError != _errorMsg)
			emit filterErrorMsgChanged();
		
		incRevision();
		db().transactionWriteEnd();
	}
}

void Filter::dbLoad()
{
	if(_id == -1)
		_id = _name == "" ? db().filterGetId(_data->id()) : db().filterGetId(_name);

	if(_id == -1)
		return;

	db().transactionReadBegin();
	
	auto	oldRFilter			= _rFilter,
			oldGeneratedFilter	= _generatedFilter,
			oldConstructorJson	= _constructorJson,
			oldConstructorR		= _constructorR;

	std::string nameInDB = "";
	db().filterLoad(_id, _rFilter, _generatedFilter, _constructorJson, _constructorR, _revision, nameInDB, _invalidated);
	assert(nameInDB == _name);

	rescanForColumns();

	if(oldRFilter			!= _rFilter)			emit rFilterChanged();
	if(oldGeneratedFilter	!= _generatedFilter)	emit generatedFilterChanged();
	if(oldConstructorJson	!= _constructorJson)	emit constructorJsonChanged();
	if(oldConstructorR		!= _constructorR)		emit constructorRChanged();
	
	dbLoadResultAndError();

	db().transactionReadEnd();
}

bool Filter::setFilterVector(const boolvec & filterResult)
{
	bool changed = false;

	if(_filtered.size() == 0)
	{
		_filtered = filterResult;
		changed = true;
	}
	else
		for(size_t i=0; i<filterResult.size(); i++)
		{
			if(_filtered[i] != filterResult[i])
				changed = true;

			_filtered[i] = filterResult[i];
		}

	if(!_data->writeBatchedToDB())
		db().filterWrite(_id, _filtered);

	calculateFilteredRowCount();

	if(changed)
		incRevision();

	return changed;
}

void Filter::setFilterValueNoDB(size_t row, bool val)
{
	_filtered[row] = val;
}

void Filter::setRowCount(size_t rows)
{
	_filtered.resize(rows);
}

void Filter::dbLoadResultAndError()
{
	assert(_id != -1);
	
	_errorMsg = db().filterLoadErrorMsg(_id);

	 if(db().filterSelect(_id, _filtered))
		emit filteredChanged(); 
	 
	 calculateFilteredRowCount();
	 

}

void Filter::dbDelete()
{
	assert(_id != -1);

	db().filterDelete(_id);
	_id = -1;
}

void Filter::incRevision()
{
	assert(_id != -1);
	
	if(!_data->writeBatchedToDB())
	{
		_revision = db().filterIncRevision(_id);
		checkForChanges();
	}
}

bool Filter::checkForUpdates()
{
	if(_id == -1)
	{
		_id = db().dataSetGetFilter(_data->id());
		
		if(_id == -1)
			return false;
	}
	else if(_revision >= db().filterGetRevision(_id))
		return false;

	if(_data->id() != -1 && _id != -1)
	{
		dbLoad();
		return true;
	}
	else
		return false;
}

void Filter::setName(const std::string &name)
{
	bool	wasChange	=_name != name;
			_name		= name;

	dbUpdate();

	if(wasChange)
		emit nameChanged();
}

void Filter::setRFilter(const std::string &rFilter)
{
	bool	wasChange	=_rFilter != rFilter;
			_rFilter	= rFilter;

	rescanForColumns();

	dbUpdate();

	if(wasChange)
		emit rFilterChanged();
}

void Filter::calculateFilteredRowCount()
{
	int newRowCount = 0;
	for(bool f : _filtered)
		if(f)
			newRowCount++;

	bool wasChange = newRowCount != _filteredRowCount;
	_filteredRowCount = newRowCount;

	if(wasChange)
		emit filteredRowCountChanged();
}

void Filter::setGeneratedFilter(const std::string &generatedFilter)
{
	bool	wasChange			=_generatedFilter != generatedFilter;
			_generatedFilter	= generatedFilter;

	dbUpdate();

	if(wasChange)
		emit generatedFilterChanged();
}


void Filter::setConstructorJson(const std::string &constructorJson)	
{ 
	bool	wasChange					=_constructorJson != constructorJson;
			_constructorJson			= constructorJson;

	rescanForColumns();

	dbUpdate(); 

	if(wasChange)
		emit constructorJsonChanged();
}

void Filter::setConstructorR(const std::string &constructorR)
{
	bool	wasChange		=_constructorR != constructorR;
			_constructorR	= constructorR;

	dbUpdate();

	if(wasChange)
		emit constructorRChanged();
}

void Filter::setInvalidated(bool invalidated)
{
	bool	wasChange		=_invalidated != invalidated;
			_invalidated	= invalidated;

	dbUpdate();

	if(wasChange)
		emit invalidatedChanged();

}

void Filter::setErrorMsg(const std::string &errorMsg)
{
	bool	wasChange	= _errorMsg != errorMsg;
			_errorMsg	= errorMsg;

	dbUpdateErrorMsg();

	if(wasChange)
		emit filterErrorMsgChanged();
}

stringset Filter::columnsUsedInConstructor() const
{
	return _columnsInConstructorJson;
}

stringset Filter::columnsUsedInRFilter() const
{
	return _columnsUsedInRFilter;
}

bool Filter::filterNameIsFree(const std::string &filterName)
{
	return -1 == DatabaseInterface::singleton()->filterGetId(filterName);
}

void Filter::reset()
{
	if(!_data->writeBatchedToDB())
		db().filterClear(_id);

	incRevision();
	_filtered = boolvec(_data->rowCount(), true);
}

DatabaseInterface		& Filter::db()			{ return *DatabaseInterface::singleton(); }
const DatabaseInterface & Filter::db() const	{ return *DatabaseInterface::singleton(); }

void Filter::rescanForColumns()
{
	_columnsUsedInRFilter		= data()->findUsedColumnNames(_rFilter);
	_columnsInConstructorJson	= JsonUtilities::convertDragNDropFilterJSONToSet(_constructorJson);
}


QHash<int, QByteArray> Filter::roleNames() const
{
	static bool						set = false;
	static QHash<int, QByteArray> roles = QAbstractTableModel::roleNames();

	if(!set)
	{
		for(const auto & enumString : dataPkgRolesToStringMap())
			roles[int(enumString.first)] = QString::fromStdString(enumString.second).toUtf8();

		set = true;
	}

	return roles;
}

int Filter::rowCount(const QModelIndex &parent) const
{
	return parent.isValid() ? 0 : filtered().size();
}

int Filter::columnCount(const QModelIndex &parent) const
{
	return parent.isValid() ? 0 : 1;
}

QVariant Filter::data(const QModelIndex &index, int role) const
{
	if(!index.isValid())
		return QVariant();
	
	
	if(index.row() >= rowCount() || index.column() >= columnCount())
		return QVariant(); // if there is no data then it doesn't matter what role we play
	
	switch(role)
	{
	case Qt::DisplayRole:									
	case int(dataPkgRoles::filter):							return QVariant(filtered()[index.row()]);
	}
	
	return QVariant();
}

const QString & Filter::defaultRFilter()
{
	static QString defaultFilter;

	const QString forceTranslatedStuffToAlwaysBeAComment =
		tr(
			"Above you see the code that JASP generates for both value filtering and the drag&drop filter."					"\n"
			"This default result is stored in 'generatedFilter' and can be replaced or combined with a custom filter."		"\n"
			"To combine you can append clauses using '&': 'generatedFilter & customFilter & perhapsAnotherFilter'"			"\n"
			"Click the (i) icon in the lower right corner for further help."												"\n");

	defaultFilter = "# " + tq(stringUtils::replaceBy(fq(forceTranslatedStuffToAlwaysBeAComment), "\n", "\n# ") + "\n\ngeneratedFilter");

	return defaultFilter;
}

void Filter::setRFilterQ(const QString &newRFilter) { setRFilter(			fq(newRFilter));			}

void Filter::setConstructorRQ(const QString &newConstructorR) { setGeneratedFilter(	fq(newConstructorR));		}

void Filter::setGeneratedFilterQ(const QString &newGeneratedFilter) { setConstructorJson(	fq(newGeneratedFilter));	}

void Filter::setConstructorJsonQ(const QString &newconstructorJson) { setConstructorR(		fq(newconstructorJson));	}

void Filter::setFilterErrorMsgQ(const QString &newFilterErrorMsg) { setErrorMsg(			fq(newFilterErrorMsg));		}

void Filter::setStatusBarText(const QString &newStatusBarText)
{
	_statusBarText  = newStatusBarText;
}
