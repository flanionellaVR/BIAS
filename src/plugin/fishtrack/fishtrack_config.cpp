#include "fishtrack_config.hpp"
#include <cmath>

namespace bias
{
    FishTrackConfig::FishTrackConfig()
    {
        computeBgMode = false;
        bgImageFilePath = QString("");
        nFramesSkipBgEst = 100;
        maxTrackQueueLength = 10000;
        trackFilePath = QString("");
        showForeground = false;
        previewMaxSize = 1024;
        cropCamera = true;
        bgVideoInterval = 30.0;
        simLibraryPath = QString("");
        simSeed = 0;
        simMmPerPixel = 0.1356;
        simFps = 60.0;
    }

    int FishTrackConfig::originPointsNeeded(FishRoiType roiType)
    {
        if (roiType == FISH_ROI_RECTANGLE) return 4;
        if (roiType == FISH_ROI_CIRCLE) return 3;
        return 0;
    }

    bool FishTrackConfig::origin(QPointF& originPos) const
    {
        int needed = originPointsNeeded(track.roiType);
        if (needed == 0 || originPoints.size() != needed) {
            return false;
        }
        if (needed == 4) {
            originPos = (originPoints[0] + originPoints[1] + originPoints[2] + originPoints[3]) / 4.0;
            return true;
        }
        // the centre of the circle through three points
        const QPointF a = originPoints[0], b = originPoints[1], c = originPoints[2];
        double d = 2.0 * (a.x() * (b.y() - c.y()) + b.x() * (c.y() - a.y()) + c.x() * (a.y() - b.y()));
        if (std::abs(d) < 1e-9) {
            return false; // on one line
        }
        double a2 = a.x() * a.x() + a.y() * a.y();
        double b2 = b.x() * b.x() + b.y() * b.y();
        double c2 = c.x() * c.x() + c.y() * c.y();
        originPos = QPointF((a2 * (b.y() - c.y()) + b2 * (c.y() - a.y()) + c2 * (a.y() - b.y())) / d,
                (a2 * (c.x() - b.x()) + b2 * (a.x() - c.x()) + c2 * (b.x() - a.x())) / d);
        return true;
    }

    QVariantMap FishTrackConfig::toMap() const
    {
        QVariantMap configMap;
        QVariantList points;
        for (const QPointF& p : originPoints) {
            points.append(QVariant(QVariantList{ p.x(), p.y() }));
        }
        configMap.insert("originPoints", points);
        configMap.insert("computeBgMode", computeBgMode);
        configMap.insert("bgImageFilePath", bgImageFilePath);
        configMap.insert("nFramesSkipBgEst", nFramesSkipBgEst);
        configMap.insert("algorithm", QString::fromStdString(fishTrackAlgorithmToString(track.algorithm)));
        configMap.insert("downsampleFactor", track.downsampleFactor);
        configMap.insert("refineFullRes", track.refineFullRes);
        configMap.insert("fishVsBgMode", QString::fromStdString(fishVsBgModeToString(track.fishVsBgMode)));
        configMap.insert("relativeThreshold", track.relativeThreshold);
        configMap.insert("backgroundThreshold", track.backgroundThreshold);
        configMap.insert("minArea", track.minArea);
        configMap.insert("roiType", QString::fromStdString(fishRoiTypeToString(track.roiType)));
        configMap.insert("roiCenterX", track.roiCenterX);
        configMap.insert("roiCenterY", track.roiCenterY);
        configMap.insert("roiRadius", track.roiRadius);
        configMap.insert("roiLeft", track.roiLeft);
        configMap.insert("roiTop", track.roiTop);
        configMap.insert("roiWidth", track.roiWidth);
        configMap.insert("roiHeight", track.roiHeight);
        configMap.insert("bgFadeTime", track.bgFadeTime);
        configMap.insert("bgVideoInterval", bgVideoInterval);
        configMap.insert("headFromShape", track.headFromShape);
        configMap.insert("maxCandidates", track.maxCandidates);
        configMap.insert("speedScale", track.speedScale);
        configMap.insert("maskAdaptFrames", track.maskAdaptFrames);
        configMap.insert("maskUpdateLikelihood", track.maskUpdateLikelihood);
        configMap.insert("shiftTolerance", track.shiftTolerance);
        configMap.insert("mergeCells", track.mergeCells);
        configMap.insert("fillHoles", track.fillHoles);
        configMap.insert("bootstrapMinArea", track.bootstrapMinArea);
        configMap.insert("bootstrapMaxArea", track.bootstrapMaxArea);
        configMap.insert("bootstrapMinElongation", track.bootstrapMinElongation);
        configMap.insert("relearnAfter", track.relearnAfter);
        configMap.insert("mustMoveWithin", track.mustMoveWithin);
        configMap.insert("stillAnywhere", track.stillAnywhere);
        configMap.insert("maxSpeed", track.maxSpeed);
        configMap.insert("reachSlack", track.reachSlack);
        configMap.insert("moveToAcquireAfter", track.moveToAcquireAfter);
        configMap.insert("movedWindow", track.movedWindow);
        configMap.insert("movedRadius", track.movedRadius);
        configMap.insert("acquireMinFishLikelihood", track.acquireMinFishLikelihood);
        configMap.insert("pickedUpMustMove", track.pickedUpMustMove);
        configMap.insert("boutWindow", track.boutWindow);
        configMap.insert("minFollowFishLikelihood", track.minFollowFishLikelihood);
        configMap.insert("fishLikelihoodWindow", track.fishLikelihoodWindow);
        configMap.insert("reflectionDistance", track.reflectionDistance);
        configMap.insert("tankLeft", track.tankLeft);
        configMap.insert("tankTop", track.tankTop);
        configMap.insert("tankWidth", track.tankWidth);
        configMap.insert("tankHeight", track.tankHeight);
        configMap.insert("outsideMinContrast", track.outsideMinContrast);
        configMap.insert("weightByContrast", track.weightByContrast);
        configMap.insert("unstableCellWeight", track.unstableCellWeight);
        configMap.insert("maxArea", track.maxArea);
        configMap.insert("maxAreaFactor", track.maxAreaFactor);
        configMap.insert("shapeSigma", track.shapeSigma);
        configMap.insert("areaSigma", track.areaSigma);
        configMap.insert("positionNoise", track.positionNoise);
        configMap.insert("pathTracking", track.pathTracking);
        configMap.insert("pathMissLikelihood", track.pathMissLikelihood);
        configMap.insert("pathEnterLikelihood", track.pathEnterLikelihood);
        configMap.insert("minLikelihood", track.minLikelihood);
        configMap.insert("maxTrackQueueLength", maxTrackQueueLength);
        configMap.insert("trackFilePath", trackFilePath);
        configMap.insert("showForeground", showForeground);
        configMap.insert("previewMaxSize", previewMaxSize);
        configMap.insert("cropCamera", cropCamera);
        configMap.insert("simLibraryPath", simLibraryPath);
        configMap.insert("simSeed", simSeed);
        configMap.insert("simMmPerPixel", simMmPerPixel);
        configMap.insert("simFps", simFps);
        return configMap;
    }

    // Values which are missing in the map keep their current value
    RtnStatus FishTrackConfig::fromMap(QVariantMap configMap)
    {
        RtnStatus rtnStatus;

        auto readBool = [&](const char* key, bool& value) {
            if (!configMap.contains(key)) return;
            if (configMap[key].canConvert<bool>()) value = configMap[key].toBool();
            else { rtnStatus.success = false; rtnStatus.appendMessage(QString("unable to convert %1 to bool").arg(key)); }
        };
        auto readInt = [&](const char* key, int& value, int minValue) {
            if (!configMap.contains(key)) return;
            bool ok = false;
            int v = configMap[key].toInt(&ok);
            if (ok && v >= minValue) value = v;
            else { rtnStatus.success = false; rtnStatus.appendMessage(QString("%1 must be an integer of at least %2").arg(key).arg(minValue)); }
        };
        auto readDouble = [&](const char* key, double& value) {
            if (!configMap.contains(key)) return;
            bool ok = false;
            double v = configMap[key].toDouble(&ok);
            if (ok) value = v;
            else { rtnStatus.success = false; rtnStatus.appendMessage(QString("unable to convert %1 to a number").arg(key)); }
        };
        auto readString = [&](const char* key, QString& value) {
            if (!configMap.contains(key)) return;
            if (configMap[key].canConvert<QString>()) value = configMap[key].toString();
            else { rtnStatus.success = false; rtnStatus.appendMessage(QString("unable to convert %1 to string").arg(key)); }
        };

        readBool("computeBgMode", computeBgMode);
        readString("bgImageFilePath", bgImageFilePath);
        readInt("nFramesSkipBgEst", nFramesSkipBgEst, 1);
        if (configMap.contains("algorithm")) {
            if (!fishTrackAlgorithmFromString(configMap["algorithm"].toString().toStdString(), track.algorithm)) {
                rtnStatus.success = false;
                rtnStatus.appendMessage(QString("unknown algorithm %1").arg(configMap["algorithm"].toString()));
            }
        }
        readInt("downsampleFactor", track.downsampleFactor, 1);
        readBool("refineFullRes", track.refineFullRes);
        if (configMap.contains("fishVsBgMode")) {
            if (!fishVsBgModeFromString(configMap["fishVsBgMode"].toString().toStdString(), track.fishVsBgMode)) {
                rtnStatus.success = false;
                rtnStatus.appendMessage(QString("unknown fishVsBgMode %1").arg(configMap["fishVsBgMode"].toString()));
            }
        }
        readDouble("relativeThreshold", track.relativeThreshold);
        readInt("backgroundThreshold", track.backgroundThreshold, 0);
        readInt("minArea", track.minArea, 1);
        if (configMap.contains("roiType")) {
            QString roiType = configMap["roiType"].toString().toLower();
            if (!fishRoiTypeFromString(roiType.toStdString(), track.roiType)) { rtnStatus.success = false; rtnStatus.appendMessage(QString("unknown roiType %1").arg(roiType)); }
        }
        readDouble("roiCenterX", track.roiCenterX);
        readDouble("roiCenterY", track.roiCenterY);
        readDouble("roiRadius", track.roiRadius);
        readDouble("roiLeft", track.roiLeft);
        readDouble("roiTop", track.roiTop);
        readDouble("roiWidth", track.roiWidth);
        readDouble("roiHeight", track.roiHeight);
        readDouble("bgFadeTime", track.bgFadeTime);
        readDouble("bgVideoInterval", bgVideoInterval);
        readString("simLibraryPath", simLibraryPath);
        readInt("simSeed", simSeed, 0);
        readDouble("simMmPerPixel", simMmPerPixel);
        readDouble("simFps", simFps);
        readBool("headFromShape", track.headFromShape);
        readInt("maxCandidates", track.maxCandidates, 1);
        readDouble("speedScale", track.speedScale);
        readInt("maskAdaptFrames", track.maskAdaptFrames, 1);
        readDouble("maskUpdateLikelihood", track.maskUpdateLikelihood);
        readInt("shiftTolerance", track.shiftTolerance, 0);
        readInt("mergeCells", track.mergeCells, 0);
        readInt("fillHoles", track.fillHoles, 0);
        readDouble("bootstrapMinArea", track.bootstrapMinArea);
        readDouble("bootstrapMaxArea", track.bootstrapMaxArea);
        readDouble("bootstrapMinElongation", track.bootstrapMinElongation);
        readDouble("relearnAfter", track.relearnAfter);
        readDouble("mustMoveWithin", track.mustMoveWithin);
        readBool("stillAnywhere", track.stillAnywhere);
        readDouble("maxSpeed", track.maxSpeed);
        readDouble("reachSlack", track.reachSlack);
        readDouble("moveToAcquireAfter", track.moveToAcquireAfter);
        readDouble("movedWindow", track.movedWindow);
        readDouble("movedRadius", track.movedRadius);
        readDouble("acquireMinFishLikelihood", track.acquireMinFishLikelihood);
        readBool("pickedUpMustMove", track.pickedUpMustMove);
        readDouble("boutWindow", track.boutWindow);
        readDouble("minFollowFishLikelihood", track.minFollowFishLikelihood);
        readDouble("fishLikelihoodWindow", track.fishLikelihoodWindow);
        readDouble("reflectionDistance", track.reflectionDistance);
        readDouble("tankLeft", track.tankLeft);
        readDouble("tankTop", track.tankTop);
        readDouble("tankWidth", track.tankWidth);
        readDouble("tankHeight", track.tankHeight);
        readDouble("outsideMinContrast", track.outsideMinContrast);
        readBool("weightByContrast", track.weightByContrast);
        readDouble("unstableCellWeight", track.unstableCellWeight);
        readDouble("maxArea", track.maxArea);
        readDouble("maxAreaFactor", track.maxAreaFactor);
        readDouble("shapeSigma", track.shapeSigma);
        readDouble("areaSigma", track.areaSigma);
        readDouble("positionNoise", track.positionNoise);
        readBool("pathTracking", track.pathTracking);
        readDouble("pathMissLikelihood", track.pathMissLikelihood);
        readDouble("pathEnterLikelihood", track.pathEnterLikelihood);
        readDouble("minLikelihood", track.minLikelihood);
        readInt("maxTrackQueueLength", maxTrackQueueLength, 1);
        readString("trackFilePath", trackFilePath);
        readBool("showForeground", showForeground);
        readInt("previewMaxSize", previewMaxSize, 64);
        readBool("cropCamera", cropCamera);
        if (configMap.contains("originPoints")) {
            // a list of [x, y]
            QList<QPointF> points;
            bool ok = configMap["originPoints"].canConvert<QVariantList>();
            for (const QVariant& item : configMap["originPoints"].toList()) {
                QVariantList xy = item.toList();
                bool okX = false, okY = false;
                double x = xy.size() == 2 ? xy[0].toDouble(&okX) : 0.0;
                double y = xy.size() == 2 ? xy[1].toDouble(&okY) : 0.0;
                if (!okX || !okY) { ok = false; break; }
                points.append(QPointF(x, y));
            }
            if (ok) originPoints = points;
            else { rtnStatus.success = false; rtnStatus.appendMessage(QString("originPoints must be a list of [x, y]")); }
        }
        return rtnStatus;
    }
}
