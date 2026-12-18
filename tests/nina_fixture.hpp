// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/nina_fixture.hpp
// Purpose:       An invented N.I.N.A. template sequence for the tests, of
//                the shape the site's own template has: a start area, a
//                target area with 1 target block of 3 parts, an end area
//                and a trigger over the whole.
// Created:       2026-12-18
// Last Modified: 2026-12-18
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Laid out as N.I.N.A. 3.2 writes a sequence (Newtonsoft.Json with type
// names and references preserved): every object has "$id", numbered in the
// order of the file, and a second mention is a "$ref". As in the site's
// template, the "Loop until time" holds no time source of its own: its
// SelectedProvider is a "$ref" to the one in the "Wait for time". Every
// value is invented; the target is M 42 for no reason but that it is a
// target.
#pragma once

#include <string>

namespace nina_fixture {

// The class names, as N.I.N.A. writes them.
#define NF_SEQ "NINA.Sequencer."
#define NF_ITEMS "\"$type\": \"System.Collections.ObjectModel." \
    "ObservableCollection`1[[NINA.Sequencer.SequenceItem.ISequenceItem, " \
    "NINA.Sequencer]], System.ObjectModel\""
#define NF_CONDS "\"$type\": \"System.Collections.ObjectModel." \
    "ObservableCollection`1[[NINA.Sequencer.Conditions.ISequenceCondition, " \
    "NINA.Sequencer]], System.ObjectModel\""
#define NF_TRIGS "\"$type\": \"System.Collections.ObjectModel." \
    "ObservableCollection`1[[NINA.Sequencer.Trigger.ISequenceTrigger, " \
    "NINA.Sequencer]], System.ObjectModel\""
#define NF_STRATEGY "\"Strategy\": {\"$type\": \"" NF_SEQ \
    "Container.ExecutionStrategy.SequentialStrategy, NINA.Sequencer\"}"
#define NF_M42 "\"RAHours\": 5, \"RAMinutes\": 35, \"RASeconds\": 17.3, " \
    "\"NegativeDec\": true, \"DecDegrees\": 5, \"DecMinutes\": 23, " \
    "\"DecSeconds\": 28.0"
#define NF_COORDS "\"$type\": \"NINA.Astrometry.InputCoordinates, " \
    "NINA.Astrometry\""

// The template's text.
inline std::string
template_text()
{
    return
"{\n"
"  \"$id\": \"1\", \"$type\": \"" NF_SEQ "Container.SequenceRootContainer, NINA.Sequencer\",\n"
"  " NF_STRATEGY ", \"Name\": \"invented-template\",\n"
"  \"Conditions\": {\"$id\": \"2\", " NF_CONDS ", \"$values\": []},\n"
"  \"IsExpanded\": true,\n"
"  \"Items\": {\"$id\": \"3\", " NF_ITEMS ", \"$values\": [\n"
"    {\"$id\": \"4\", \"$type\": \"" NF_SEQ "Container.StartAreaContainer, NINA.Sequencer\",\n"
"     " NF_STRATEGY ", \"Name\": \"Start\",\n"
"     \"Conditions\": {\"$id\": \"5\", " NF_CONDS ", \"$values\": []}, \"IsExpanded\": true,\n"
"     \"Items\": {\"$id\": \"6\", " NF_ITEMS ", \"$values\": [\n"
"       {\"$id\": \"7\", \"$type\": \"" NF_SEQ "SequenceItem.Telescope.UnparkScope, NINA.Sequencer\",\n"
"        \"Parent\": {\"$ref\": \"4\"}, \"ErrorBehavior\": 0, \"Attempts\": 1}]},\n"
"     \"Triggers\": {\"$id\": \"8\", " NF_TRIGS ", \"$values\": []},\n"
"     \"Parent\": {\"$ref\": \"1\"}, \"ErrorBehavior\": 0, \"Attempts\": 1},\n"
"    {\"$id\": \"9\", \"$type\": \"" NF_SEQ "Container.TargetAreaContainer, NINA.Sequencer\",\n"
"     " NF_STRATEGY ", \"Name\": \"Targets\",\n"
"     \"Conditions\": {\"$id\": \"10\", " NF_CONDS ", \"$values\": []}, \"IsExpanded\": true,\n"
"     \"Items\": {\"$id\": \"11\", " NF_ITEMS ", \"$values\": [\n"
"       {\"$id\": \"12\", \"$type\": \"" NF_SEQ "Container.DeepSkyObjectContainer, NINA.Sequencer\",\n"
"        \"Target\": {\"$id\": \"13\", \"$type\": \"NINA.Astrometry.InputTarget, NINA.Astrometry\",\n"
"          \"Expanded\": true, \"TargetName\": \"M 42\", \"PositionAngle\": 0.0,\n"
"          \"InputCoordinates\": {\"$id\": \"14\", " NF_COORDS ", " NF_M42 "}},\n"
"        \"ExposureInfoListExpanded\": false,\n"
"        \"ExposureInfoList\": {\"$id\": \"15\", \"$type\": \"NINA.Core.Utility.AsyncObservableCollection`1[[" NF_SEQ "Utility.ExposureInfo, NINA.Sequencer]], NINA.Core\",\n"
"          \"$values\": [{\"$id\": \"16\", \"$type\": \"" NF_SEQ "Utility.ExposureInfo, NINA.Sequencer\", \"Count\": 12, \"ExposureTime\": 300.0}]},\n"
"        " NF_STRATEGY ", \"Name\": \"M 42\",\n"
"        \"Conditions\": {\"$id\": \"17\", " NF_CONDS ", \"$values\": []}, \"IsExpanded\": true,\n"
"        \"Items\": {\"$id\": \"18\", " NF_ITEMS ", \"$values\": [\n"
"          {\"$id\": \"19\", \"$type\": \"" NF_SEQ "Container.SequentialContainer, NINA.Sequencer\",\n"
"           " NF_STRATEGY ", \"Name\": \"Target preparation instructions\",\n"
"           \"Conditions\": {\"$id\": \"20\", " NF_CONDS ", \"$values\": []}, \"IsExpanded\": true,\n"
"           \"Items\": {\"$id\": \"21\", " NF_ITEMS ", \"$values\": [\n"
"             {\"$id\": \"22\", \"$type\": \"" NF_SEQ "SequenceItem.Utility.WaitForAltitude, NINA.Sequencer\",\n"
"              \"Data\": {\"$id\": \"23\", \"$type\": \"" NF_SEQ "SequenceItem.Utility.WaitLoopData, NINA.Sequencer\",\n"
"                \"Coordinates\": {\"$id\": \"24\", " NF_COORDS ", " NF_M42 "}, \"Offset\": 20.0, \"Comparator\": 3},\n"
"              \"Parent\": {\"$ref\": \"19\"}, \"ErrorBehavior\": 0, \"Attempts\": 1},\n"
"             {\"$id\": \"25\", \"$type\": \"" NF_SEQ "SequenceItem.Utility.WaitForTime, NINA.Sequencer\",\n"
"              \"Hours\": 22, \"Minutes\": 0, \"MinutesOffset\": 0, \"Seconds\": 0,\n"
"              \"SelectedProvider\": {\"$id\": \"26\", \"$type\": \"" NF_SEQ "Utility.DateTimeProvider.TimeProvider, NINA.Sequencer\"},\n"
"              \"Parent\": {\"$ref\": \"19\"}, \"ErrorBehavior\": 0, \"Attempts\": 1},\n"
"             {\"$id\": \"27\", \"$type\": \"" NF_SEQ "SequenceItem.Autofocus.RunAutofocus, NINA.Sequencer\",\n"
"              \"Parent\": {\"$ref\": \"19\"}, \"ErrorBehavior\": 0, \"Attempts\": 1},\n"
"             {\"$id\": \"28\", \"$type\": \"" NF_SEQ "SequenceItem.Platesolving.Center, NINA.Sequencer\",\n"
"              \"Inherited\": true, \"Coordinates\": {\"$id\": \"29\", " NF_COORDS ", " NF_M42 "},\n"
"              \"Parent\": {\"$ref\": \"19\"}, \"ErrorBehavior\": 0, \"Attempts\": 1}]},\n"
"           \"Triggers\": {\"$id\": \"30\", " NF_TRIGS ", \"$values\": []},\n"
"           \"Parent\": {\"$ref\": \"12\"}, \"ErrorBehavior\": 0, \"Attempts\": 1},\n"
"          {\"$id\": \"31\", \"$type\": \"" NF_SEQ "Container.SequentialContainer, NINA.Sequencer\",\n"
"           " NF_STRATEGY ", \"Name\": \"Target imaging instructions\",\n"
"           \"Conditions\": {\"$id\": \"32\", " NF_CONDS ", \"$values\": [\n"
"             {\"$id\": \"33\", \"$type\": \"" NF_SEQ "Conditions.SunAltitudeCondition, NINA.Sequencer\",\n"
"              \"Data\": {\"$id\": \"34\", \"$type\": \"" NF_SEQ "SequenceItem.Utility.WaitLoopData, NINA.Sequencer\",\n"
"                \"Coordinates\": {\"$id\": \"35\", " NF_COORDS ", \"RAHours\": 0, \"RAMinutes\": 0, \"RASeconds\": 0.0, \"NegativeDec\": false, \"DecDegrees\": 0, \"DecMinutes\": 0, \"DecSeconds\": 0.0},\n"
"                \"Offset\": -12.0, \"Comparator\": 3},\n"
"              \"Parent\": {\"$ref\": \"31\"}},\n"
"             {\"$id\": \"36\", \"$type\": \"" NF_SEQ "Conditions.TimeCondition, NINA.Sequencer\",\n"
"              \"Hours\": 23, \"Minutes\": 0, \"MinutesOffset\": 0, \"Seconds\": 0,\n"
"              \"SelectedProvider\": {\"$ref\": \"26\"}, \"Parent\": {\"$ref\": \"31\"}}]},\n"
"           \"IsExpanded\": true,\n"
"           \"Items\": {\"$id\": \"37\", " NF_ITEMS ", \"$values\": [\n"
"             {\"$id\": \"38\", \"$type\": \"" NF_SEQ "SequenceItem.Imaging.TakeExposure, NINA.Sequencer\",\n"
"              \"ExposureTime\": 300.0, \"Gain\": 100, \"Offset\": 50,\n"
"              \"Binning\": {\"$id\": \"39\", \"$type\": \"NINA.Core.Model.Equipment.BinningMode, NINA.Core\", \"X\": 1, \"Y\": 1},\n"
"              \"ImageType\": \"LIGHT\", \"ExposureCount\": 40,\n"
"              \"Parent\": {\"$ref\": \"31\"}, \"ErrorBehavior\": 0, \"Attempts\": 1}]},\n"
"           \"Triggers\": {\"$id\": \"40\", " NF_TRIGS ", \"$values\": [\n"
"             {\"$id\": \"41\", \"$type\": \"" NF_SEQ "Trigger.Guider.DitherAfterExposures, NINA.Sequencer\",\n"
"              \"AfterExposures\": 1,\n"
"              \"TriggerRunner\": {\"$id\": \"42\", \"$type\": \"" NF_SEQ "Container.SequentialContainer, NINA.Sequencer\",\n"
"                " NF_STRATEGY ", \"Name\": null,\n"
"                \"Conditions\": {\"$id\": \"43\", " NF_CONDS ", \"$values\": []}, \"IsExpanded\": true,\n"
"                \"Items\": {\"$id\": \"44\", " NF_ITEMS ", \"$values\": []},\n"
"                \"Triggers\": {\"$id\": \"45\", " NF_TRIGS ", \"$values\": []},\n"
"                \"Parent\": null, \"ErrorBehavior\": 0, \"Attempts\": 1},\n"
"              \"Parent\": {\"$ref\": \"31\"}}]},\n"
"           \"Parent\": {\"$ref\": \"12\"}, \"ErrorBehavior\": 0, \"Attempts\": 1},\n"
"          {\"$id\": \"46\", \"$type\": \"" NF_SEQ "Container.SequentialContainer, NINA.Sequencer\",\n"
"           " NF_STRATEGY ", \"Name\": \"Target closure instructions\",\n"
"           \"Conditions\": {\"$id\": \"47\", " NF_CONDS ", \"$values\": []}, \"IsExpanded\": true,\n"
"           \"Items\": {\"$id\": \"48\", " NF_ITEMS ", \"$values\": [\n"
"             {\"$id\": \"49\", \"$type\": \"" NF_SEQ "SequenceItem.Guider.StopGuiding, NINA.Sequencer\",\n"
"              \"Parent\": {\"$ref\": \"46\"}, \"ErrorBehavior\": 0, \"Attempts\": 1},\n"
"             {\"$id\": \"50\", \"$type\": \"" NF_SEQ "SequenceItem.Telescope.ParkScope, NINA.Sequencer\",\n"
"              \"Parent\": {\"$ref\": \"46\"}, \"ErrorBehavior\": 0, \"Attempts\": 1}]},\n"
"           \"Triggers\": {\"$id\": \"51\", " NF_TRIGS ", \"$values\": []},\n"
"           \"Parent\": {\"$ref\": \"12\"}, \"ErrorBehavior\": 0, \"Attempts\": 1}]},\n"
"        \"Triggers\": {\"$id\": \"52\", " NF_TRIGS ", \"$values\": []},\n"
"        \"Parent\": {\"$ref\": \"9\"}, \"ErrorBehavior\": 0, \"Attempts\": 1}]},\n"
"     \"Triggers\": {\"$id\": \"53\", " NF_TRIGS ", \"$values\": []},\n"
"     \"Parent\": {\"$ref\": \"1\"}, \"ErrorBehavior\": 0, \"Attempts\": 1},\n"
"    {\"$id\": \"54\", \"$type\": \"" NF_SEQ "Container.EndAreaContainer, NINA.Sequencer\",\n"
"     " NF_STRATEGY ", \"Name\": \"End\",\n"
"     \"Conditions\": {\"$id\": \"55\", " NF_CONDS ", \"$values\": []}, \"IsExpanded\": true,\n"
"     \"Items\": {\"$id\": \"56\", " NF_ITEMS ", \"$values\": []},\n"
"     \"Triggers\": {\"$id\": \"57\", " NF_TRIGS ", \"$values\": []},\n"
"     \"Parent\": {\"$ref\": \"1\"}, \"ErrorBehavior\": 0, \"Attempts\": 1}]},\n"
"  \"Triggers\": {\"$id\": \"58\", " NF_TRIGS ", \"$values\": [\n"
"    {\"$id\": \"59\", \"$type\": \"" NF_SEQ "Trigger.MeridianFlip.MeridianFlipTrigger, NINA.Sequencer\",\n"
"     \"Parent\": {\"$ref\": \"1\"}}]},\n"
"  \"Parent\": null, \"ErrorBehavior\": 0, \"Attempts\": 1\n"
"}\n";
}

#undef NF_SEQ
#undef NF_ITEMS
#undef NF_CONDS
#undef NF_TRIGS
#undef NF_STRATEGY
#undef NF_M42
#undef NF_COORDS

}  // namespace nina_fixture
