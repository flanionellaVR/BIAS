#include "background_data_ufmf.hpp"
#include "stamped_image.hpp"
#include <cstring>
#include <algorithm>
#include <opencv2/core/core.hpp>

// TEST
// ------------------------------------------------------------------
#include <QThread>
// ------------------------------------------------------------------

namespace bias
{ 
    BackgroundData_ufmf::BackgroundData_ufmf()  
    {
        binSize_ = 1;
        numBins_ = 0;
        numRows_ = 0;
        numCols_ = 0;
        binPtr_ = NULL;
        cntPtr_ = NULL;
        nFrames_ = 0;
    }


    BackgroundData_ufmf::BackgroundData_ufmf(
            StampedImage stampedImg, 
            unsigned int numBins, 
            unsigned int binSize
            )
    {
        numBins_ = numBins;
        binSize_ = binSize;
        numRows_ = stampedImg.image.rows;
        numCols_ = stampedImg.image.cols;

        // Sizes and indices are computed as size_t: with 32 bit arithmetic
        // rows*cols*bins overflows for large images (e.g. 4504x4504 with 256
        // bins), which gave a too small buffer and writes outside of it.
        const size_t numPixels = size_t(numRows_)*size_t(numCols_);

        binPtr_ = std::shared_ptr<unsigned int>(
                new unsigned int[numPixels*size_t(numBins_)],
                std::default_delete<unsigned int[]>()
                );

        cntPtr_ = std::shared_ptr<unsigned long>(
                new unsigned long[numPixels],
                std::default_delete<unsigned long[]>()
                );
        clear();
    }


    void BackgroundData_ufmf::addImage(StampedImage stampedImg)
    {
        unsigned int bin;
        unsigned int pix;
        size_t binInd;
        size_t cntInd;
        unsigned int  *binPtr = binPtr_.get();
        unsigned long *cntPtr = cntPtr_.get();
        const size_t numPixels = size_t(numRows_)*size_t(numCols_);

        QThread *thisThread = QThread::currentThread();

        for (unsigned int row=0; row < numRows_; row++)
        {
            for (unsigned int col=0; col< numCols_; col++)
            {
                pix = (unsigned int) (stampedImg.image.at<uchar>(row,col));
                bin = pix/binSize_;
                if (bin >= numBins_)
                {
                    bin = numBins_ - 1;
                }

                cntInd = size_t(col) + size_t(numCols_)*size_t(row);
                binInd = cntInd + numPixels*size_t(bin);

                *(binPtr + binInd) += 1;
                *(cntPtr + cntInd) += 1;

                // Yield to another thread - this helps keep frame rate steady
                thisThread -> yieldCurrentThread();
            } 

        } 
        nFrames_++;
    }

    int BackgroundData_ufmf::getNFrames()
    {
		return nFrames_;
	}

    cv::Mat BackgroundData_ufmf::getMedianImage() const
    {
        unsigned int bin;
        unsigned int binValue = 0;
        unsigned int *binPtr = binPtr_.get();
        const size_t numPixels = size_t(numRows_)*size_t(numCols_);
        size_t pixInd;

        unsigned long cntTotal;
        unsigned long cntHalf;
        unsigned long cntCurrent;
        unsigned long *cntPtr = cntPtr_.get();

        float medianScale = float(binSize_);
        float medianShift = (medianScale - 1.0)/2.0;
        float median;

        cv::Mat medianMat(numRows_, numCols_, CV_8UC1);

        QThread *thisThread = QThread::currentThread();

        for (unsigned int row=0; row<numRows_; row++)
        {
            for (unsigned int col=0; col<numCols_; col++)
            {
                // Get total and half total # of counts for current pixel
                pixInd = size_t(col) + size_t(numCols_)*size_t(row);
                cntTotal = *(cntPtr + pixInd);
                cntHalf = cntTotal/2;

                // Find first bin such that at least half of all counts are in a
                // bin with a value smaller than of equal to itself.
                for (bin=0,cntCurrent=0; (bin<numBins_) && (cntCurrent<=cntHalf); bin++)
                {
                    binValue = *(binPtr + pixInd + numPixels*size_t(bin));
                    cntCurrent += binValue;
                }

                // Compute the median bin value
                if ((cntTotal%2!=0) || ((cntHalf-(cntCurrent-binValue)) > 1))
                {
                    median = float(bin-1);
                }
                else
                {
                    median = (float(bin-1)-0.5);
                }

                // Median clamp - in case of values outside of range (shouldn't happen)
                // --------------------------------------------------------------------
                //median = (median < 0)   ?   0 : median;
                //median = (median > 255) ? 255 : median;
                //---------------------------------------------------------------------

                // Adjust to get the median pixal value
                median = medianScale*median + medianShift;
                medianMat.at<uchar>(row,col) = uchar(median);

                // Yield to another thread - this helps keep frame rate steady
                thisThread -> yieldCurrentThread();

            } // for j


        } // for i

        return medianMat;
    }

    void BackgroundData_ufmf::clear()
    {
        const size_t numPixels = size_t(numRows_)*size_t(numCols_);
        std::fill_n(binPtr_.get(), numPixels*size_t(numBins_), 0);
        std::fill_n(cntPtr_.get(), numPixels, 0);
        nFrames_ = 0;
    }

} // namespace bias
