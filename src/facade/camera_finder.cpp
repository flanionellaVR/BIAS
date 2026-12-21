#include "guid.hpp"
#include "camera_finder.hpp"
#include "exception.hpp"
#include "camera.hpp"
#include <iostream>
#include <sstream>
#include "runtime_library.hpp"
#ifdef WITH_SPIN
#include "SpinnakerC.h"
#include "node_map_spin.hpp"
#include "string_node_spin.hpp"
#endif
#ifdef WITH_ARENA
#include "utils_arena.hpp"
#endif

namespace bias {

    CameraFinder::CameraFinder()
    {
        createQueryContext_fc2();
        createQueryContext_dc1394();
        createQueryContext_spin();
        createQueryContext_arena();
        update();
    };

    CameraFinder::~CameraFinder() 
    {
        destroyQueryContext_fc2();
        destroyQueryContext_dc1394();
        destroyQueryContext_spin();
        destroyQueryContext_arena();
    };

    void CameraFinder::update() 
    {
        guidSet_.clear();
        update_fc2();
        update_dc1394();
        // A failure of the camera SDK to list its cameras is logged and leaves
        // the camera list empty: BIAS still starts, e.g. to play back video files.
        try
        {
            update_spin();
        }
        catch (RuntimeError &runtimeError)
        {
            std::cerr << "Spinnaker camera enumeration failed: " << runtimeError.what() << std::endl;
        }
        try
        {
            update_arena();
        }
        catch (RuntimeError &runtimeError)
        {
            std::cerr << "Arena SDK camera enumeration failed: " << runtimeError.what() << std::endl;
        }
    }

    void CameraFinder::printGuid() 
    {
        std::cout << std::endl;
        std::cout << "-----------------------" << std::endl;
        std::cout << " CameraFinder Guid List" << std::endl;
        std::cout << "-----------------------" << std::endl;
        std::cout << std::endl;
        std::cout << getGuidListAsString();
    }

    std::string CameraFinder::getGuidListAsString()
    {
        int count;
        std::stringstream ss;

        GuidSet::iterator it;
        for (it=guidSet_.begin(), count=0; it!=guidSet_.end(); it++, count++) 
        {
            Guid guid = *it;
            ss << "[" << count << "] " << guid << std::endl;
        }
        ss << std::endl;
        return ss.str();
    }

    unsigned int CameraFinder::numberOfCameras() 
    {
        return static_cast<unsigned int>(guidSet_.size());
    }

    Guid CameraFinder::getGuidByIndex(unsigned int index)
    {
        if (index >= guidSet_.size()) {
            std::stringstream ssError;
            ssError << __FUNCTION__;
            ssError << ": unable to get FlyCapture2 guid by index";
            throw RuntimeError(ERROR_FC2_GET_GUID, ssError.str());
        }
        GuidSet::iterator it = guidSet_.begin();
        std::advance(it,index);
        return *it;
    }

    GuidSet CameraFinder::getGuidSet()
    {
        update();
        return guidSet_;
    }

    GuidList CameraFinder::getGuidList()
    {
        GuidList guidList;
        update();
        std::copy(guidSet_.begin(), guidSet_.end(), std::back_inserter(guidList)); 
        return guidList;
    }

    CameraPtrSet CameraFinder::createCameraPtrSet()
    {
        CameraPtrSet camPtrSet;
        for (GuidSet::iterator it=guidSet_.begin(); it!=guidSet_.end(); it++)
        {
            CameraPtr camPtr = std::make_shared<Camera>(*it);
            camPtrSet.insert(camPtr);
        }
        return camPtrSet;
    }

    CameraPtrList CameraFinder::createCameraPtrList()
    {
        CameraPtrList camPtrList;
        for (GuidSet::iterator it=guidSet_.begin(); it!=guidSet_.end(); it++)
        {
            CameraPtr camPtr = std::make_shared<Camera>(*it);
            camPtrList.push_back(camPtr);
        }
        return camPtrList;
    }

#ifdef WITH_FC2

    // FlyCapture2 specific features
    // ------------------------------------------------------------------------

    void CameraFinder::createQueryContext_fc2()
    {
        fc2Error error = fc2CreateContext(&queryContext_fc2_);
        if (error != FC2_ERROR_OK) 
        {
            std::stringstream ssError;
            ssError << __PRETTY_FUNCTION__;
            ssError << ": unable to create FlyCapture2 context";
            throw RuntimeError(ERROR_FC2_CREATE_CONTEXT, ssError.str());
        }
    }

    void CameraFinder::destroyQueryContext_fc2()
    {
        fc2Error error = fc2DestroyContext(queryContext_fc2_);
        if (error != FC2_ERROR_OK) 
        {
            std::stringstream ssError;
            ssError << __PRETTY_FUNCTION__;
            ssError << ": unable to destroy FlyCapture2 context";
            throw RuntimeError(ERROR_FC2_DESTROY_CONTEXT, ssError.str());
        }
    }

    void CameraFinder::update_fc2()
    {
        fc2Error error;
        fc2PGRGuid guid_fc2;
        unsigned int numCameras = 0;

        // Get number of attached cameras.
        error = fc2GetNumOfCameras(queryContext_fc2_, &numCameras);
        if (error != FC2_ERROR_OK) 
        {
            std::stringstream ssError;
            ssError << __PRETTY_FUNCTION__;
            ssError << ": unable to enumerate FlyCapture2 cameras";
            throw RuntimeError(ERROR_FC2_ENUMERATE_CAMERAS, ssError.str());
        }

        // Get attached camera guids - add to guid set 
        for (int i=0; i<numCameras; i++) 
        {
            error = fc2GetCameraFromIndex(queryContext_fc2_, i, &guid_fc2);
            if (error != FC2_ERROR_OK) 
            {
                std::stringstream ssError;
                ssError << __PRETTY_FUNCTION__;
                ssError << ": unable to get FlyCapture2 camera guid from index";
                throw RuntimeError(ERROR_FC2_GET_CAMERA_FROM_INDEX, ssError.str());
            }
            else 
            {
                guidSet_.insert(Guid(guid_fc2));
            }
        }
    }

#else

    // Dummy methods for when FlyCapture2 is not included
    // ------------------------------------------------------------------------

    void CameraFinder::createQueryContext_fc2() {}
    void CameraFinder::destroyQueryContext_fc2() {}
    void CameraFinder::update_fc2() {}

#endif

#ifdef WITH_DC1394

    // Libdc1394 specific features
    // ------------------------------------------------------------------------

    void CameraFinder::createQueryContext_dc1394()
    {
        queryContext_dc1394_ = NULL;
        queryContext_dc1394_ = dc1394_new();
        if ( !queryContext_dc1394_ ) 
        {
            std::stringstream ssError;
            ssError << __PRETTY_FUNCTION__;
            ssError << ": error creating dc1394_t" << std::endl;
            throw RuntimeError(ERROR_DC1394_CREATE_CONTEXT, ssError.str());
        }
    }

    void CameraFinder::destroyQueryContext_dc1394() 
    {
        dc1394_free(queryContext_dc1394_);
        queryContext_dc1394_ = NULL;
    }

    void CameraFinder::update_dc1394()
    {
        dc1394error_t error;
        dc1394camera_list_t *cameraList;

        if ( !queryContext_dc1394_ ) 
        {
            std::stringstream ssError;
            ssError << __PRETTY_FUNCTION__;
            ssError << ": error updating dc1394 context is NULL" << std::endl;
            throw RuntimeError(ERROR_DC1394_NULL_POINTER, ssError.str());
        }
        
        // Get number of attached cameras
        error = dc1394_camera_enumerate(queryContext_dc1394_, &cameraList);
        if (error != DC1394_SUCCESS)  
        {
            std::stringstream ssError;
            ssError << __PRETTY_FUNCTION__;
            ssError << ": unable to enumerate dc1394 camears, error code ";
            ssError << error  << std::endl;
            throw RuntimeError(ERROR_DC1394_ENUMERATE_CAMERAS, ssError.str());
        }

        // Add attached camera guids to the guid set.
        for (int i=0; i<(cameraList->num); i++) 
        {
            guidSet_.insert(Guid( cameraList -> ids[i].guid));
        }
        dc1394_camera_free_list(cameraList);
    }

#else

    // Dummy methods for when libdc1394 is not included
    // ------------------------------------------------------------------------

    void CameraFinder::createQueryContext_dc1394() {}
    void CameraFinder::destroyQueryContext_dc1394() {}
    void CameraFinder::update_dc1394() {}

#endif

#ifdef WITH_SPIN

    // Spinnaker specific features
    // ------------------------------------------------------------------------
    
    void CameraFinder::createQueryContext_spin()
    {
        spinAvailable_ = false;
        queryContext_spin_ = nullptr;

        // The Spinnaker library is delay loaded - check that it is installed 
        // before the first call into it (see runtime_library.hpp).
        if (!isRuntimeLibraryAvailable(BIAS_SPIN_RUNTIME_LIB))
        {
            std::cout << "Spinnaker runtime (" << BIAS_SPIN_RUNTIME_LIB << ") not found - FLIR cameras are not available" << std::endl;
            return;
        }

        spinError error = SPINNAKER_ERR_SUCCESS;
        error = spinSystemGetInstance(&queryContext_spin_);
        if (error != SPINNAKER_ERR_SUCCESS) 
        {
            queryContext_spin_ = nullptr;
            std::cerr << __FUNCTION__ << ": unable to create Spinnaker query context, error=" << error;
            std::cerr << " - FLIR cameras are not available" << std::endl;
            return;
        }
        spinAvailable_ = true;
    }



    void CameraFinder::destroyQueryContext_spin()
    {
        if (!spinAvailable_)
        {
            return;
        }
        spinAvailable_ = false;
        spinError error = SPINNAKER_ERR_SUCCESS;
		error = spinSystemReleaseInstance(queryContext_spin_);
        if (error != SPINNAKER_ERR_SUCCESS) 
        {
            std::stringstream ssError;
            ssError << __FUNCTION__;
            ssError << ": unable to create Spinnaker query context, error=" << error;
            throw RuntimeError(ERROR_SPIN_DESTROY_CONTEXT, ssError.str());
        }
    }

    void CameraFinder::update_spin()
    {
        if (!spinAvailable_)
        {
            return;
        }

        // Get camera list and number of cameras
        spinCameraList hCameraList = NULL;
        size_t numCameras = 0;

        // Create empty camera list
        spinError error = spinCameraListCreateEmpty(&hCameraList);
        if (error != SPINNAKER_ERR_SUCCESS)
        {
            std::stringstream ssError;
            ssError << __FUNCTION__;
            ssError << ": unable to create Spinnaker empty camera list, error=" << error;
            throw RuntimeError(ERROR_SPIN_CREATE_CAMERA_LIST, ssError.str());
        }

        // Retrieve cameras from system
        error = spinSystemGetCameras(queryContext_spin_, hCameraList);
        if (error != SPINNAKER_ERR_SUCCESS)
        {
            std::stringstream ssError;
            ssError << __FUNCTION__;
            ssError << ": unable to enumerate Spinnaker cameras, error=" << error;
            throw RuntimeError(ERROR_SPIN_ENUMERATE_CAMERAS, ssError.str());
        }

        // Retrieve number of cameras
        error = spinCameraListGetSize(hCameraList, &numCameras);
        if (error != SPINNAKER_ERR_SUCCESS)
        {
            std::stringstream ssError;
            ssError << __FUNCTION__;
            ssError << ": unable to get number of Spinnaker cameras list, error=" << error;
            throw RuntimeError(ERROR_SPIN_CAMERA_LIST_SIZE, ssError.str());
        }

        for (int i=0; i<numCameras; i++)
        {
            // Get camera
            spinCamera hCam = nullptr;
			NodeMapCamera_spin nodeMapCamera_;
            NodeMapTLDevice_spin nodeMapTLDevice_;
            CameraInfo_spin cameraInfo_;

            error = spinCameraListGet(hCameraList, i, &hCam);
            if (error != SPINNAKER_ERR_SUCCESS)
            {
                std::stringstream ssError;
                ssError << __FUNCTION__;
                ssError << ": unable to get Spinnaker camera, error=" << error;
                throw RuntimeError(ERROR_SPIN_GET_CAMERA, ssError.str());
            }

            //Rutuja
            //Newer spinnaker has different guid and serialNumber.
            //Changed to get serialNumber to grab correct cameraPtr.
            nodeMapTLDevice_ = NodeMapTLDevice_spin(hCam);
            cameraInfo_ = nodeMapTLDevice_.cameraInfo();
            std::string serialNumber = cameraInfo_.serialNumber();


            // Get GUID from camera
            size_t bufSize = 64;
            std::vector<char> bufVec(bufSize);
            error = spinCameraGetUniqueID(hCam,&bufVec[0],&bufSize);
            if (error != SPINNAKER_ERR_SUCCESS)
            {
                std::stringstream ssError;
                ssError << __FUNCTION__;
                ssError << ": unable to get GUID for Spinnaker camera, error=" << error;
                throw RuntimeError(ERROR_SPIN_GET_CAMERA_GUID, ssError.str());
            }
            printf("GUID number %s ", serialNumber.c_str());
            std::string guidString = std::string(serialNumber);
            guidSet_.insert(Guid(guidString));

            // Release Camera
            error = spinCameraRelease(hCam);
            if (error != SPINNAKER_ERR_SUCCESS)
            {
                std::stringstream ssError;
                ssError << __FUNCTION__;
                ssError << ": unable to get Spinnaker camera, error=" << error;
                throw RuntimeError(ERROR_SPIN_RELEASE_CAMERA, ssError.str());
            }
        }


        // Clear Spinnaker camera list
        error = spinCameraListClear(hCameraList);
        if (error != SPINNAKER_ERR_SUCCESS)
        {
            std::stringstream ssError;
            ssError << __FUNCTION__;
            ssError << ": unable to clear Spinnaker camera list, error=" << error;
            throw RuntimeError(ERROR_SPIN_CLEAR_CAMERA_LIST, ssError.str());
        }

        // Destroy Spinnaker camera list
        error = spinCameraListDestroy(hCameraList);
        if (error != SPINNAKER_ERR_SUCCESS)
        {
            std::stringstream ssError;
            ssError << __FUNCTION__;
            ssError << ": unable to destroy Spinnaker camera list, error=" << error;
            throw RuntimeError(ERROR_SPIN_DESTROY_CAMERA_LIST, ssError.str());
        }

    }


    std::string CameraFinder::getSpinnakerVersionString()
    {
        if (!spinAvailable_)
        {
            return std::string("not installed");
        }
        spinLibraryVersion version;
        spinError error = spinSystemGetLibraryVersion(queryContext_spin_, &version);
        if (error != SPINNAKER_ERR_SUCCESS)
        {
            std::stringstream ssError;
            ssError << __FUNCTION__;
            ssError << ": unable to get Spinnaker library version, error=" << error;
            throw RuntimeError(ERROR_SPIN_GET_LIBRARY_VERSION, ssError.str());
        }
        std::stringstream ssVersion;
        ssVersion << version.major << "." << version.minor << "." << version.type << "." << version.build;
        return ssVersion.str();
    }

#else

    // Dummy methods for when Spinnaker is not included
    // ------------------------------------------------------------------------

    void CameraFinder::createQueryContext_spin() {}
    void CameraFinder::destroyQueryContext_spin() {}
    void CameraFinder::update_spin() {}

    std::string CameraFinder::getSpinnakerVersionString()
    {
        return std::string("N/A");
    }

#endif

#ifdef WITH_ARENA

    // Arena SDK (LUCID) specific features
    // ------------------------------------------------------------------------

    void CameraFinder::createQueryContext_arena()
    {
        // Hold a reference to the shared Arena system for the lifetime of the
        // finder so that it isn't opened and closed for every update.
        arenaAvailable_ = false;

        // The Arena library is delay loaded - check that it is installed before
        // the first call into it (see runtime_library.hpp).
        if (!isRuntimeLibraryAvailable(BIAS_ARENA_RUNTIME_LIB))
        {
            std::cout << "Arena SDK runtime (" << BIAS_ARENA_RUNTIME_LIB << ") not found - LUCID cameras are not available" << std::endl;
            return;
        }

        try
        {
            acquireSystem_arena();
        }
        catch (RuntimeError &runtimeError)
        {
            std::cerr << runtimeError.what() << " - LUCID cameras are not available" << std::endl;
            return;
        }
        haveQueryContext_arena_ = true;
        arenaAvailable_ = true;
    }


    void CameraFinder::destroyQueryContext_arena()
    {
        if (haveQueryContext_arena_)
        {
            haveQueryContext_arena_ = false;
            releaseSystem_arena();
        }
    }


    void CameraFinder::update_arena()
    {
        if (!arenaAvailable_)
        {
            return;
        }

        std::vector<std::string> serialVec = findCameraSerials_arena();
        for (auto &serial : serialVec)
        {
            guidSet_.insert(Guid::fromSerialNumber_arena(serial));
        }
    }


    std::string CameraFinder::getArenaVersionString()
    {
        if (!arenaAvailable_)
        {
            return std::string("not installed");
        }
        return getVersionString_arena();
    }

#else

    // Dummy methods for when the Arena SDK is not included
    // ------------------------------------------------------------------------

    void CameraFinder::createQueryContext_arena() {}
    void CameraFinder::destroyQueryContext_arena() {}
    void CameraFinder::update_arena() {}

    std::string CameraFinder::getArenaVersionString()
    {
        return std::string("N/A");
    }

#endif


    std::string CameraFinder::getCameraSdkVersionString()
    {
        std::stringstream ssVersion;
#if defined(WITH_SPIN)
        ssVersion << "Spinnaker version " << getSpinnakerVersionString();
#elif defined(WITH_ARENA)
        ssVersion << "Arena SDK version " << getArenaVersionString();
#else
        ssVersion << "Camera SDK: none";
#endif
        return ssVersion.str();
    }


    bool CameraFinder::isSpinnakerAvailable()
    {
        return spinAvailable_;
    }


    bool CameraFinder::isArenaAvailable()
    {
        return arenaAvailable_;
    }

} // namespace bias
